// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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

#include "DesktopShortcut.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QObject>
#include <QTextStream>

#include "BuildConfig.h"
#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#elif !defined(Q_OS_MACOS)
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <system_error>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace DesktopShortcut
{

namespace
{
#if defined(Q_OS_WIN)
// https://stackoverflow.com/a/63443879
HRESULT createWindowsLink(const LPCWSTR target, const LPCWSTR shortcut,
                          const LPCWSTR description, const LPCWSTR arguments)
{
    if (target == nullptr || *target == L'\0' || shortcut == nullptr ||
        *shortcut == L'\0')
    {
        return E_INVALIDARG;
    }
    const HRESULT co_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool should_uninit = SUCCEEDED(co_init);
    if (FAILED(co_init) && co_init != RPC_E_CHANGED_MODE)
    {
        return co_init;
    }

    IShellLinkW* shell_link = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr,
                                      CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                      IID_PPV_ARGS_Helper(&shell_link));
    if (SUCCEEDED(result))
    {
        result = shell_link->SetPath(target);
        if (SUCCEEDED(result))
        {
            result = shell_link->SetArguments(arguments);
        }
        if (SUCCEEDED(result))
        {
            result = shell_link->SetDescription(description);
        }
        if (SUCCEEDED(result))
        {
            IPersistFile* persist_file = nullptr;
            result = shell_link->QueryInterface(
                IID_IPersistFile, IID_PPV_ARGS_Helper(&persist_file));
            if (SUCCEEDED(result))
            {
                result = persist_file->Save(shortcut, TRUE);
                persist_file->Release();
            }
        }
        shell_link->Release();
    }
    if (should_uninit)
    {
        CoUninitialize();
    }
    return result;
}

QString quoteWindowsCommandLineArg(QString arg)
{
    arg.replace(u'\r', u' ');
    arg.replace(u'\n', u' ');
    QString out;
    out.reserve(arg.size() + 4);
    out.append(u'"');
    qsizetype pending_backslashes = 0;
    for (const QChar ch : arg)
    {
        if (ch == u'\\')
        {
            ++pending_backslashes;
            continue;
        }
        if (ch == u'"')
        {
            out.append(QString(pending_backslashes * 2 + 1, u'\\'));
            out.append(u'"');
            pending_backslashes = 0;
            continue;
        }
        if (pending_backslashes > 0)
        {
            out.append(QString(pending_backslashes, u'\\'));
            pending_backslashes = 0;
        }
        out.append(ch);
    }
    if (pending_backslashes > 0)
    {
        out.append(QString(pending_backslashes * 2, u'\\'));
    }
    out.append(u'"');
    return out;
}
#endif

bool isDesktopControlChar(QChar ch) noexcept
{
    const ushort code = ch.unicode();
    return code < 0x20 || (code >= 0x7f && code <= 0x9f) || code == 0x2028 ||
           code == 0x2029;
}

#if !defined(Q_OS_MACOS)
QString sanitizeShortcutStem(QStringView raw, const QString& fallback)
{
    QString stem = FS::removeInvalidFilenameChars(raw);
    stem.replace(".."_L1, "_"_L1);
    if (stem.isEmpty())
    {
        return fallback;
    }
    return stem;
}
#endif

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
QString escapeDesktopString(QStringView raw)
{
    QString out;
    out.reserve(raw.size());
    bool has_visible = false;
    for (const QChar ch : raw)
    {
        if (ch == u'\\')
        {
            out.append(u"\\\\"_s);
            has_visible = true;
        }
        else if (isDesktopControlChar(ch))
        {
            out.append(u' ');
        }
        else
        {
            out.append(ch);
            if (ch != u' ')
            {
                has_visible = true;
            }
        }
    }
    if (!has_visible)
    {
        return {};
    }
    if (out.front() == u' ')
    {
        out.replace(0, 1, u"\\s"_s);
    }
    if (out.back() == u' ')
    {
        out.replace(out.size() - 1, 1, u"\\s"_s);
    }
    return out;
}

QString errnoMessage(int err)
{
    return QString::fromStdString(
        std::error_code(err, std::generic_category()).message());
}
#endif
}  // namespace

QString quoteDesktopExecArg(QString arg)
{
    for (QChar& ch : arg)
    {
        if (isDesktopControlChar(ch))
        {
            ch = u' ';
        }
    }
    arg.replace(u'\\', u"\\\\\\\\"_s);
    arg.replace(u'"', u"\\\\\""_s);
    arg.replace(u'`', u"\\\\`"_s);
    arg.replace(u'$', u"\\\\$"_s);
    arg.replace(u'%', u"%%"_s);
    return u"\""_s + arg + u"\""_s;
}

Result<QString> create(const MinecraftInstance& instance,
                       const Options& options)
{
#if defined(Q_OS_MACOS)
    Q_UNUSED(instance);
    Q_UNUSED(options);
    return Unexpected(
        QObject::tr("Creating desktop shortcuts is not supported on macOS."));
#else
    const QString desktop = options.directory.isEmpty() ? FS::getDesktopDir()
                                                        : options.directory;
    if (desktop.isEmpty())
    {
        return Unexpected(
            QObject::tr("Could not determine the desktop directory."));
    }
    const QFileInfo desktop_info(desktop);
    if (!desktop_info.exists() || !desktop_info.isDir())
    {
        return Unexpected(
            QObject::tr("Target directory '%1' does not exist.").arg(desktop));
    }

    const QString executable_path =
        options.executable_path.isEmpty()
            ? QCoreApplication::applicationFilePath()
            : options.executable_path;
#if defined(Q_OS_WIN)
    const bool needs_executable = true;
#else
    const bool needs_executable = !options.is_flatpak;
#endif
    if (needs_executable && executable_path.isEmpty())
    {
        return Unexpected(
            QObject::tr("Could not determine the launcher executable path."));
    }

    const QString instance_id = instance.id();
    const QString name = instance.name();
    const QString safe_name = sanitizeShortcutStem(name, u"Instance"_s);

#if defined(Q_OS_WIN)
    const QString shortcut_stem = sanitizeShortcutStem(
        QObject::tr("Launch %1").arg(safe_name), u"Launch %1"_s.arg(safe_name));
    const QString filename = shortcut_stem + u".lnk"_s;
    if (!FS::isSafeFileName(filename))
    {
        return Unexpected(
            QObject::tr("Could not construct a safe shortcut file name."));
    }
    const QString abs_desktop = QDir(desktop).absolutePath();
    const QString shortcut_path =
        QDir::toNativeSeparators(FS::pathCombine(abs_desktop, filename));
    const QFileInfo shortcut_info(shortcut_path);
    if (shortcut_info.isSymbolicLink() || shortcut_info.isJunction())
    {
        return Unexpected(
            QObject::tr("Refusing to overwrite symlink '%1'.")
                .arg(shortcut_path));
    }
    const std::wstring target_w =
        QDir::toNativeSeparators(executable_path).toStdWString();
    const std::wstring shortcut_w = shortcut_path.toStdWString();
    const std::wstring description_w =
        QObject::tr("Launch instance %1").arg(name).toStdWString();
    QString arguments;
    if (!options.data_dir.isEmpty())
    {
        arguments = u"-d %1 "_s.arg(quoteWindowsCommandLineArg(
            QDir::toNativeSeparators(options.data_dir)));
    }
    arguments += u"-l %1"_s.arg(quoteWindowsCommandLineArg(instance_id));
    const std::wstring arguments_w = arguments.toStdWString();
    const HRESULT hr = createWindowsLink(target_w.c_str(), shortcut_w.c_str(),
                                         description_w.c_str(),
                                         arguments_w.c_str());
    if (FAILED(hr))
    {
        return Unexpected(
            QObject::tr("Failed to create desktop shortcut '%1' (0x%2).")
                .arg(shortcut_path,
                     QString::number(static_cast<unsigned long>(hr), 16)));
    }
    return shortcut_path;
#else
    const QString safe_instance_id =
        sanitizeShortcutStem(instance_id, safe_name);
    const QString filename = u"Launch %1.desktop"_s.arg(safe_instance_id);
    if (!FS::isSafeFileName(filename))
    {
        return Unexpected(
            QObject::tr("Could not construct a safe shortcut file name."));
    }
    const QString exec_command =
        options.is_flatpak ? u"flatpak run org.polymc.PolyMC"_s
                           : quoteDesktopExecArg(executable_path);
    QString desktop_name = escapeDesktopString(name);
    if (desktop_name.isEmpty())
    {
        desktop_name = escapeDesktopString(safe_name);
    }
    QString icon_name = BuildConfig.LAUNCHER_DESKTOPFILENAME;
    if (icon_name.endsWith(".desktop"_L1))
    {
        icon_name.chop(8);
    }
    icon_name = escapeDesktopString(icon_name);

    const QString shortcut_path = FS::pathCombine(desktop, filename);
    if (QFileInfo(shortcut_path).isSymLink())
    {
        return Unexpected(
            QObject::tr("Refusing to overwrite symlink '%1'.")
                .arg(shortcut_path));
    }

    const QByteArray native_path = QFile::encodeName(shortcut_path);
    const int fd =
        ::open(native_path.constData(),
               O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0755);
    if (fd < 0)
    {
        const int open_errno = errno;
        const bool is_symlink_err = (open_errno == ELOOP)
#if defined(Q_OS_FREEBSD)
                                    || (open_errno == EMLINK)
#elif defined(Q_OS_NETBSD)
                                    || (open_errno == EFTYPE)
#endif
            ;
        if (is_symlink_err)
        {
            return Unexpected(
                QObject::tr("Refusing to overwrite symlink '%1'.")
                    .arg(shortcut_path));
        }
        if (open_errno == ENXIO)
        {
            return Unexpected(
                QObject::tr("Refusing to overwrite non-regular file '%1'.")
                    .arg(shortcut_path));
        }
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, errnoMessage(open_errno)));
    }

    struct stat st{};
    if (::fstat(fd, &st) != 0)
    {
        const int stat_errno = errno;
        ::close(fd);
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, errnoMessage(stat_errno)));
    }
    if (!S_ISREG(st.st_mode))
    {
        ::close(fd);
        return Unexpected(
            QObject::tr("Refusing to overwrite non-regular file '%1'.")
                .arg(shortcut_path));
    }
    if (::ftruncate(fd, 0) != 0)
    {
        const int trunc_errno = errno;
        ::close(fd);
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, errnoMessage(trunc_errno)));
    }

    QFile shortcut_file;
    if (!shortcut_file.open(fd, QFile::WriteOnly, QFileDevice::AutoCloseHandle))
    {
        const QString err = shortcut_file.errorString();
        ::close(fd);
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, err));
    }

    QTextStream out(&shortcut_file);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=" << desktop_name << "\n";
    if (!icon_name.isEmpty())
    {
        out << "Icon=" << icon_name << "\n";
    }
    out << "Exec=" << exec_command;
    if (!options.data_dir.isEmpty())
    {
        out << " -d " << quoteDesktopExecArg(options.data_dir);
    }
    out << " -l " << quoteDesktopExecArg(instance_id) << " %U\n"
        << "Terminal=false\n";
    out.flush();
    const bool stream_ok = (out.status() == QTextStream::Ok);
    const bool flushed = shortcut_file.flush();
    const bool file_ok = (shortcut_file.error() == QFileDevice::NoError);
    const QString pre_close_error = shortcut_file.errorString();
    bool perms_ok = true;
    int perms_errno = 0;
    if (stream_ok && flushed && file_ok)
    {
        if (::fchmod(fd, (st.st_mode & 07777) | S_IXUSR) != 0)
        {
            perms_ok = false;
            perms_errno = errno;
        }
    }
    shortcut_file.close();
    const bool close_ok = (shortcut_file.error() == QFileDevice::NoError);
    if (!stream_ok || !flushed || !file_ok || !perms_ok || !close_ok)
    {
        QString reason;
        if (!stream_ok || !flushed || !file_ok)
        {
            reason = pre_close_error;
        }
        else if (!perms_ok)
        {
            reason = errnoMessage(perms_errno);
        }
        else
        {
            reason = shortcut_file.errorString();
        }
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, reason));
    }
    return shortcut_path;
#endif
#endif
}

}  // namespace DesktopShortcut
