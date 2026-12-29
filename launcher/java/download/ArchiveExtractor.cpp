// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "ArchiveExtractor.h"
#include "Logging.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QList>
#include <QObject>

#include "ArchiveReader.h"
#include "FileSystem.h"
#include "tasks/TransferProgress.h"

using namespace Qt::StringLiterals;

namespace ArchiveExtractor
{

namespace
{

QFileDevice::Permissions toPermissions(uint32_t mode) noexcept
{
    QFileDevice::Permissions permissions;
    if (mode & 0400U)
    {
        permissions |= QFileDevice::ReadOwner | QFileDevice::ReadUser;
    }
    if (mode & 0200U)
    {
        permissions |= QFileDevice::WriteOwner | QFileDevice::WriteUser;
    }
    if (mode & 0100U)
    {
        permissions |= QFileDevice::ExeOwner | QFileDevice::ExeUser;
    }
    if (mode & 0040U)
    {
        permissions |= QFileDevice::ReadGroup;
    }
    if (mode & 0020U)
    {
        permissions |= QFileDevice::WriteGroup;
    }
    if (mode & 0010U)
    {
        permissions |= QFileDevice::ExeGroup;
    }
    if (mode & 0004U)
    {
        permissions |= QFileDevice::ReadOther;
    }
    if (mode & 0002U)
    {
        permissions |= QFileDevice::WriteOther;
    }
    if (mode & 0001U)
    {
        permissions |= QFileDevice::ExeOther;
    }
    return permissions;
}

struct DeferredLink
{
    QString m_path;
    QString m_target;
    bool m_hard = false;
};

}  // namespace

Result<> extract(const QString& archive, const QString& target)
{
    return extract(archive, target, nullptr);
}

Result<> extract(const QString& archive, const QString& target,
                 std::shared_ptr<TransferProgress> progress)
{
    const QFileInfo archive_info(archive);
    if (!archive_info.isFile())
    {
        return Unexpected(QObject::tr("Could not open %1").arg(archive));
    }

    Archive::Reader reader;
    if (const auto open_res =
            reader.open(archive, Archive::ReadMode::AllSupported);
        !open_res)
    {
        return Unexpected(QObject::tr("Could not open %1: %2")
                              .arg(archive, open_res.error()));
    }

    const int64_t archive_size = archive_info.size();
    if (progress && archive_size > 0)
    {
        progress->bar_is_bytes.store(true, std::memory_order_relaxed);
        progress->bar_total.store(archive_size, std::memory_order_relaxed);
    }

    if (!FS::ensureFolderPathExists(target))
    {
        return Unexpected(QObject::tr("Could not create %1").arg(target));
    }

    QList<DeferredLink> links;

    while (true)
    {
        auto next_res = reader.nextEntry();
        if (!next_res)
        {
            return Unexpected(next_res.error().isEmpty()
                                  ? QObject::tr("Unexpected end of archive.")
                                  : std::move(next_res).error());
        }
        if (!next_res.value())
        {
            break;
        }
        const Archive::EntryInfo& info = *next_res.value();

        QStringView name(info.m_name);
        while (name.startsWith("./"_L1))
        {
            name = name.sliced(2);
        }
        if (name.isEmpty() || name == "."_L1)
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
            continue;
        }

        const auto resolved =
            name.contains(u'\\')
                ? std::nullopt
                : FS::resolvePathInside(target, name, info.m_is_directory);
        if (!resolved)
        {
            return Unexpected(
                QObject::tr(
                    "Archive entry %1 points outside of the target folder.")
                    .arg(name));
        }
        const QString path = *resolved;

        if (info.m_is_regular)
        {
            auto write_res = reader.extractEntryToFile(path, progress.get());
            if (!write_res)
            {
                return Unexpected(std::move(write_res).error());
            }
            if (info.m_has_mode && info.m_mode != 0)
            {
                QFile::setPermissions(path, toPermissions(info.m_mode));
            }
            if (progress)
            {
                progress->done_items.fetch_add(1, std::memory_order_relaxed);
            }
        }
        else if (info.m_is_directory)
        {
            if (!FS::ensureFolderPathExists(path))
            {
                return Unexpected(QObject::tr("Could not create %1").arg(path));
            }
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
        }
        else if (info.m_is_symlink || info.m_is_hardlink)
        {
            const QString& link_name = info.m_is_hardlink
                                           ? info.m_hardlink_target
                                           : info.m_symlink_target;
            bool link_valid = !link_name.isEmpty() &&
                              !link_name.startsWith(u'/') &&
                              !link_name.contains(u'\\') &&
                              !QDir::isAbsolutePath(link_name);
#ifdef Q_OS_WIN
            if (link_name.contains(u':'))
            {
                link_valid = false;
            }
#endif
            QString link_target;
            if (link_valid)
            {
                if (info.m_is_symlink)
                {
                    const QString resolved_target = QDir::cleanPath(
                        QFileInfo(path).absoluteDir().absoluteFilePath(
                            link_name));
                    link_valid = FS::isPathInside(target, resolved_target);
                    link_target = link_name;
                }
                else
                {
                    const auto resolved_hard =
                        FS::resolvePathInside(target, link_name);
                    link_valid = resolved_hard.has_value();
                    if (resolved_hard)
                    {
                        link_target = *resolved_hard;
                    }
                }
            }
            if (!link_valid)
            {
                return Unexpected(
                    QObject::tr("Archive link %1 points outside of the target "
                                "folder.")
                        .arg(name));
            }
            links.append({path, link_target, info.m_is_hardlink});
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
        }
        else
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
            }
        }
    }

    // Links go last, so their targets exist.
    for (const auto& link : std::as_const(links))
    {
        if (!FS::isPathInside(target, link.m_path))
        {
            return Unexpected(
                QObject::tr(
                    "Archive link %1 points outside of the target folder.")
                    .arg(link.m_path));
        }
        FS::ensureFilePathExists(link.m_path);
        if (link.m_hard)
        {
            if (!FS::isPathInside(target, link.m_target))
            {
                return Unexpected(
                    QObject::tr(
                        "Archive link %1 points outside of the target folder.")
                        .arg(link.m_path));
            }
        }
        else
        {
            const QString link_parent =
                QFileInfo(link.m_path).absoluteDir().canonicalPath();
            if (link_parent.isEmpty() ||
                !FS::isPathInside(target, link_parent + u'/' + link.m_target))
            {
                return Unexpected(
                    QObject::tr(
                        "Archive link %1 points outside of the target folder.")
                        .arg(link.m_path));
            }
        }
        QFile::remove(link.m_path);
        const bool ok = link.m_hard ? QFile::copy(link.m_target, link.m_path)
                                    : QFile::link(link.m_target, link.m_path);
        if (!ok)
        {
            qCWarning(lcJava) << "Could not create link" << link.m_path << "->"
                              << link.m_target;
        }
    }

    if (progress && archive_size > 0)
    {
        progress->bar_current.store(archive_size, std::memory_order_relaxed);
    }

    return {};
}

}  // namespace ArchiveExtractor
