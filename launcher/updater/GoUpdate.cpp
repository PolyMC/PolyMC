#include "GoUpdate.h"
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSet>
#include <utility>
#include <FileSystem.h>

#include "net/Download.h"
#include "net/ChecksumValidator.h"

namespace GoUpdate
{

namespace
{
bool isSafeUpdatePath(const QString& path)
{
    if (path.isEmpty() || path.contains(QChar('\0')))
    {
        return false;
    }
    if (QDir::isAbsolutePath(path) || path.startsWith('/') ||
        path.startsWith('\\'))
    {
        return false;
    }
    if (path.size() >= 2 && path.at(1) == ':')
    {
        return false;
    }

    QString normalized = path;
    normalized.replace('\\', '/');
    if (!FS::isSafeRelativePath(normalized))
    {
        return false;
    }

    const QString cleaned = QDir::cleanPath(normalized);
    if (cleaned.isEmpty() || cleaned == "." || cleaned == ".." ||
        cleaned.startsWith("../") || cleaned.startsWith('/'))
    {
        return false;
    }
    return true;
}
}  // namespace

bool parseVersionInfo(const QByteArray& data, VersionFileList& list,
                      QString& error)
{
    QJsonParseError jsonError;
    QJsonDocument jsonDoc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error != QJsonParseError::NoError)
    {
        error = QString("Failed to parse version info JSON: %1 at %2")
                    .arg(jsonError.errorString())
                    .arg(jsonError.offset);
        qCritical() << error;
        return false;
    }

    QJsonObject json = jsonDoc.object();

    qDebug() << data;
    qDebug() << "Loading version info from JSON.";
    QJsonArray filesArray = json.value("Files").toArray();
    for (const QJsonValue& fileValue : std::as_const(filesArray))
    {
        QJsonObject fileObj = fileValue.toObject();

        QString file_path = fileObj.value("Path").toString();
        if (!isSafeUpdatePath(file_path))
        {
            error = QString("Unsafe file path in version info: %1")
                        .arg(file_path);
            qCritical() << error;
            list.clear();
            return false;
        }

        VersionFileEntry file{
            file_path,
            fileObj.value("Perms").toVariant().toInt(),
            FileSourceList(),
            fileObj.value("MD5").toString(),
        };
        qDebug() << "File" << file.path << "with perms" << file.mode;

        QJsonArray sourceArray = fileObj.value("Sources").toArray();
        for (const QJsonValue& val : std::as_const(sourceArray))
        {
            QJsonObject sourceObj = val.toObject();

            QString type = sourceObj.value("SourceType").toString();
            if (type == "http")
            {
                file.sources.append(
                    FileSource("http", sourceObj.value("Url").toString()));
            }
            else
            {
                qWarning() << "Unknown source type" << type << "ignored.";
            }
        }

        qDebug() << "Loaded info for" << file.path;

        list.append(file);
    }

    return true;
}

bool processFileLists(const VersionFileList& currentVersion,
                      const VersionFileList& newVersion,
                      const QString& rootPath, const QString& tempPath,
                      NetJob::Ptr job, OperationList& ops)
{
    // First, if we've loaded the current version's file list, we need to
    // iterate through it and delete anything in the current version's list
    // that isn't in the new version's list.
    QSet<QString> newPaths;
    newPaths.reserve(newVersion.size());
    for (const VersionFileEntry& newEntry : newVersion)
    {
        newPaths.insert(newEntry.path);
    }

    for (const VersionFileEntry& entry : currentVersion)
    {
        if (!isSafeUpdatePath(entry.path))
        {
            qCritical() << "Refusing unsafe path in current version list:"
                        << entry.path;
            ops.clear();
            return false;
        }
        QFileInfo toDelete(FS::PathCombine(rootPath, entry.path));
        if (!toDelete.exists())
        {
            qCritical() << "Expected file " << toDelete.absoluteFilePath()
                        << " doesn't exist!";
        }

        if (newPaths.contains(entry.path))
        {
            qDebug() << "Not deleting" << entry.path
                     << "because it is still present in the new version.";
        }
        else if (toDelete.exists())
        {
            ops.append(Operation::DeleteOp(entry.path));
        }
    }

    // Next, check each file in PolyMC's folder and see if we need to update
    // them.
    for (const VersionFileEntry& entry : newVersion)
    {
        if (!isSafeUpdatePath(entry.path))
        {
            qCritical() << "Refusing unsafe path in new version list:"
                        << entry.path;
            ops.clear();
            return false;
        }
        // TODO: Let's not MD5sum a ton of files on the GUI thread. We should
        // probably find a way to do this in the background.
        QString fileMD5;
        QString realEntryPath = FS::PathCombine(rootPath, entry.path);
        QFile entryFile(realEntryPath);
        QFileInfo entryInfo(realEntryPath);

        bool needs_upgrade = false;
        if (!entryFile.exists())
        {
            needs_upgrade = true;
        }
        else
        {
            bool pass = true;
            if (!entryInfo.isReadable())
            {
                qCritical() << "File " << realEntryPath << " is not readable.";
                pass = false;
            }
            if (!entryFile.open(QFile::ReadOnly))
            {
                qCritical() << "File " << realEntryPath
                            << " cannot be opened for reading.";
                pass = false;
            }
            if (!pass)
            {
                ops.clear();
                return false;
            }
        }

        if (!needs_upgrade)
        {
            QCryptographicHash hash(QCryptographicHash::Md5);
            if (!hash.addData(&entryFile))
            {
                qCritical() << "File " << realEntryPath << " cannot be read.";
                ops.clear();
                return false;
            }
            fileMD5 = QString::fromLatin1(hash.result().toHex());
            if ((fileMD5 != entry.md5))
            {
                qDebug() << "MD5Sum does not match!";
                qDebug() << "Expected:'" << entry.md5 << "'";
                qDebug() << "Got:     '" << fileMD5 << "'";
                needs_upgrade = true;
            }
        }

        // skip file. it doesn't need an upgrade.
        if (!needs_upgrade)
        {
            qDebug() << "File" << realEntryPath << " does not need updating.";
            continue;
        }

        // yep. this file actually needs an upgrade. PROCEED.
        if (entryInfo.exists() && !entryInfo.isWritable())
        {
            qCritical() << "File " << realEntryPath << " is not writable.";
            ops.clear();
            return false;
        }
        qDebug() << "Found file" << realEntryPath << " that needs updating.";

        // Go through the sources list and find one to use.
        // TODO: Make a NetAction that takes a source list and tries each of
        // them until one works. For now, we'll just use the first http one.
        bool sourceFound = false;
        for (const FileSource& source : std::as_const(entry.sources))
        {
            if (source.type != "http")
            {
                continue;
            }

            qDebug() << "Will download" << entry.path << "from" << source.url;

            // Download into tempPath using a hashed filename to avoid path
            // separator/traversal issues and name collisions.
            const QString hashedName = QString::fromLatin1(
                QCryptographicHash::hash(entry.path.toUtf8(),
                                         QCryptographicHash::Sha256)
                    .toHex());
            QString dlPath = FS::PathCombine(tempPath, hashedName);

            // We need to download the file to the updatefiles folder and add a
            // task to copy it to its install path.
            auto download = Net::Download::makeFile(source.url, dlPath);
            auto rawMd5 = QByteArray::fromHex(entry.md5.toLatin1());
            download->addValidator(
                new Net::ChecksumValidator(QCryptographicHash::Md5, rawMd5));
            job->addNetAction(download);
            ops.append(Operation::CopyOp(dlPath, entry.path, entry.mode));
            sourceFound = true;
            break;
        }
        if (!sourceFound)
        {
            qCritical() << "No usable download source for file" << entry.path;
            ops.clear();
            return false;
        }
    }
    return true;
}
}  // namespace GoUpdate
