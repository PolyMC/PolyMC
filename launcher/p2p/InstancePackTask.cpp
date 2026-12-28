// SPDX-License-Identifier: GPL-3.0-only

#include "InstancePackTask.h"

#include <QDir>
#include <QFileInfo>
#include <QPromise>
#include <QSet>
#include <QtConcurrentRun>
#include <algorithm>
#include <climits>

#include "ArchiveReader.h"
#include "FileSystem.h"
#include "MMCZip.h"
#include "SeparatorPrefixTree.h"
#include "modplatform/helpers/DownloadRecord.h"
#include "settings/INIFile.h"

using namespace Qt::StringLiterals;

namespace
{

// Compressing these again takes long and doesn't make them smaller
bool isCompressed(const QString& path)
{
    static const QSet<QString> suffixes{u"jar"_s, u"zip"_s,    u"mca"_s,
                                        u"png"_s, u"jpg"_s,    u"ogg"_s,
                                        u"gz"_s,  u"litemod"_s};
    QString name = path;
    if (name.endsWith(".disabled"_L1))
    {
        name.chop(9);
    }
    return suffixes.contains(QFileInfo(name).suffix().toLower());
}

Result<> packInstance(QPromise<Result<>>& promise,
                      const InstancePackTask::Options& options)
{
    const QString config_name = u"instance.cfg"_s;
    const QDir root(options.instanceRoot);
    const auto config = FS::read(root.filePath(config_name));
    if (!config)
    {
        return Unexpected(config.error());
    }

    QFileInfoList all_files;
    if (!MMCZip::collectFileListRecursively(options.instanceRoot, QString(),
                                            &all_files))
    {
        return Unexpected(
            InstancePackTask::tr("Can't read %1").arg(options.instanceRoot));
    }
    // The ignore files are the choices of the export dialog, the download
    // record may contain private links
    const SeparatorPrefixTree<'/'> blocked(
        options.blockedPaths +
        QStringList{config_name, u"natives"_s, u".packignore"_s,
                    u".modpackignore"_s,
                    root.relativeFilePath(
                        DownloadRecord::filePath(options.instanceRoot))});
    // By their name in the pack
    QList<std::pair<QString, QFileInfo>> files;
    qint64 total = 0;
    for (const auto& file : std::as_const(all_files))
    {
        const auto path = root.relativeFilePath(file.absoluteFilePath());
        if (!blocked.covers(path))
        {
            files.append({path, file});
            total += file.size();
        }
    }
    const QFileInfo icon(options.iconPath);
    if (!options.iconPath.isEmpty() && icon.isFile() &&
        !QFileInfo::exists(root.filePath(icon.fileName())))
    {
        files.append({icon.fileName(), icon});
        total += icon.size();
    }

    // In KiB, because this only takes an int
    promise.setProgressRange(
        0, static_cast<int>(std::clamp<qint64>(total / 1024, 1, INT_MAX)));

    const auto write_error =
        InstancePackTask::tr("Can't write %1").arg(options.outputPath);
    Archive::ZipWriter zip;
    if (!zip.open(options.outputPath) ||
        !zip.addData(config_name,
                     InstancePackTask::filterConfig(config.value())))
    {
        return Unexpected(write_error);
    }

    qint64 done = 0;
    for (const auto& [path, info] : std::as_const(files))
    {
        if (promise.isCanceled())
        {
            return {};
        }
        if (!info.isReadable())
        {
            return Unexpected(InstancePackTask::tr("Can't read %1")
                                  .arg(info.absoluteFilePath()));
        }
        zip.setCompressed(!isCompressed(path));
        if (!zip.addDiskFile(info, path))
        {
            return Unexpected(write_error);
        }
        done += info.size();
        promise.setProgressValue(
            static_cast<int>(qMin<qint64>(done / 1024, INT_MAX)));
    }
    if (!zip.close())
    {
        return Unexpected(write_error);
    }
    return {};
}

void runPackInstance(QPromise<Result<>>& promise,
                     const InstancePackTask::Options& options)
{
    promise.addResult(packInstance(promise, options));
}

}  // namespace

InstancePackTask::InstancePackTask(Options options, QObject* parent)
    : Task(parent), m_options(std::move(options))
{
    setAbortable(true);
    connect(&m_watcher, &QFutureWatcherBase::finished, this,
            &InstancePackTask::onFinished);
    connect(&m_watcher, &QFutureWatcherBase::progressValueChanged, this,
            &InstancePackTask::onProgress);
}

InstancePackTask::~InstancePackTask()
{
    m_watcher.cancel();
    m_watcher.waitForFinished();
}

bool InstancePackTask::abort()
{
    if (isRunning())
    {
        setStatus(tr("Aborting..."));
        m_watcher.cancel();
    }
    return true;
}

QByteArray InstancePackTask::filterConfig(const QByteArray& config)
{
    static const QStringList allowed{u"InstanceType"_s,
                                     u"name"_s,
                                     u"iconKey"_s,
                                     u"ManagedPack"_s,
                                     u"ManagedPackType"_s,
                                     u"ManagedPackID"_s,
                                     u"ManagedPackName"_s,
                                     u"ManagedPackVersionID"_s,
                                     u"ManagedPackVersionName"_s};
    INIFile ini;
    ini.loadFile(config);
    QByteArray result;
    for (const auto& key : allowed)
    {
        if (ini.contains(key))
        {
            result += key.toUtf8() + '=' +
                      INIFile::escape(ini[key].toString()).toUtf8() + '\n';
        }
    }
    return result;
}

void InstancePackTask::executeTask()
{
    setStatus(tr("Packing the instance..."));
    setProgress(0, 0);
    m_watcher.setFuture(QtConcurrent::run(&runPackInstance, m_options));
}

void InstancePackTask::onProgress(int value)
{
    setProgress(value, m_watcher.progressMaximum());
}

void InstancePackTask::onFinished()
{
    if (m_watcher.isCanceled())
    {
        emitAborted();
        return;
    }
    const auto result = m_watcher.result();
    if (!result)
    {
        emitFailed(result.error());
        return;
    }
    emitSucceeded();
}
