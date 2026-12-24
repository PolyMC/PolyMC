// SPDX-License-Identifier: GPL-3.0-only

#include "DownloadRecord.h"

#include "FileSystem.h"
#include "Json.h"
#include "Logging.h"
#include "modplatform/helpers/HashUtils.h"

#include <QDebug>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QtConcurrentMap>

#include <utility>

using namespace Qt::StringLiterals;

namespace DownloadRecord
{

namespace
{

constexpr int FormatVersion = 1;

// Mods can be turned on and off after the install
bool isInstalled(const QString& root, const QString& path)
{
    const auto full_path = FS::pathCombine(root, path);
    const QString suffix = u".disabled"_s;
    return QFileInfo::exists(full_path) ||
           QFileInfo::exists(path.endsWith(suffix)
                                 ? full_path.chopped(suffix.size())
                                 : full_path + suffix);
}

struct StagedFileHasher
{
    const QString& staging_path;

    QString operator()(const QString& path) const
    {
        return Hashing::ModrinthHasher(FS::pathCombine(staging_path, path))
            .computeHash();
    }
};

void keepInstalled(Record& record, const QString& root)
{
    const auto old = load(root);
    if (record.archives.isEmpty())
    {
        record.archives = old.archives;
    }
    for (auto it = old.files.cbegin(); it != old.files.cend(); ++it)
    {
        if (!record.files.contains(it.key()) && isInstalled(root, it.key()))
        {
            record.files.insert(it.key(), it.value());
        }
    }
}

}  // namespace

QString filePath(const QString& instance_root)
{
    return FS::pathCombine(instance_root, u"modpack-downloads.json"_s);
}

QString cleanUrl(const QString& url)
{
    const QUrl parsed(url);
    if (!parsed.isValid() || parsed.host().isEmpty() || parsed.isLocalFile())
    {
        return {};
    }
    return parsed.adjusted(QUrl::RemoveUserInfo).toString(QUrl::FullyEncoded);
}

Record load(const QString& instance_root)
{
    const auto path = filePath(instance_root);
    if (!QFileInfo::exists(path))
    {
        return {};
    }

    const auto doc = Json::requireDocument(path);
    if (!doc)
    {
        qCWarning(lcModPlatform)
            << "Couldn't read the download record" << path << ":" << doc.error();
        return {};
    }
    const auto obj = doc.value().object();
    if (obj["formatVersion"_L1].toInt() != FormatVersion)
    {
        qCWarning(lcModPlatform) << "Unknown version of the download record" << path;
        return {};
    }

    Record record;
    const auto archives = obj["archives"_L1].toArray();
    for (const auto& archive : archives)
    {
        record.archives.append(archive.toString());
    }
    const auto files = obj["files"_L1].toArray();
    for (const auto& value : files)
    {
        const auto file_obj = value.toObject();
        const auto file_path = file_obj["path"_L1].toString();
        if (!FS::isSafeRelativePath(file_path))
        {
            continue;
        }

        File file;
        file.url = file_obj["url"_L1].toString();
        file.sha512 = file_obj["sha512"_L1].toString();
        file.size = file_obj["size"_L1].toInteger();
        const auto flame = file_obj["curseforge"_L1].toObject();
        file.flameProjectId = flame["projectID"_L1].toInteger();
        file.flameFileId = flame["fileID"_L1].toInteger();
        record.files.insert(file_path, file);
    }
    return record;
}

bool write(const QString& staging_path, Record record,
           const QString& updated_instance_root)
{
    QStringList paths;
    for (const auto& path : record.files.keys())
    {
        // Some files are moved or skipped while installing
        if (QFileInfo::exists(FS::pathCombine(staging_path, path)))
        {
            paths.append(path);
        }
        else
        {
            record.files.remove(path);
        }
    }

    const auto hashes = QtConcurrent::blockingMapped<QStringList>(
        paths, StagedFileHasher{staging_path});
    for (int i = 0; i < paths.size(); i++)
    {
        auto& file = record.files[paths[i]];
        file.sha512 = hashes[i];
        file.size = QFileInfo(FS::pathCombine(staging_path, paths[i])).size();
    }

    keepInstalled(record, staging_path);
    if (!updated_instance_root.isEmpty())
    {
        keepInstalled(record, updated_instance_root);
    }
    if (record.isEmpty())
    {
        return true;
    }

    QJsonArray files;
    for (auto it = record.files.cbegin(); it != record.files.cend(); ++it)
    {
        QJsonObject file{{u"path"_s, it.key()},
                         {u"url"_s, it->url},
                         {u"sha512"_s, it->sha512},
                         {u"size"_s, it->size}};
        if (it->flameProjectId > 0 && it->flameFileId > 0)
        {
            file["curseforge"_L1] = QJsonObject{{u"projectID"_s, it->flameProjectId},
                                             {u"fileID"_s, it->flameFileId}};
        }
        files.append(file);
    }

    const auto written = Json::write(
        QJsonObject{
            {u"formatVersion"_s, FormatVersion},
            {u"archives"_s, QJsonArray::fromStringList(record.archives)},
            {u"files"_s, files}},
        filePath(staging_path));
    if (!written)
    {
        qCWarning(lcModPlatform)
            << "Couldn't write the download record:" << written.error();
        return false;
    }
    return true;
}

}  // namespace DownloadRecord
