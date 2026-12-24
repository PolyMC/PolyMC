// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QMap>
#include <QString>
#include <QStringList>

// Remembers what a modpack downloaded and from where, in a file in the
// instance folder
namespace DownloadRecord
{

struct File
{
    QString url;
    // Only set for files from CurseForge
    qint64 flameProjectId = 0;
    qint64 flameFileId = 0;

    // Of the installed file, filled in by write()
    QString sha512;
    qint64 size = 0;
};

struct Record
{
    // Downloads that were extracted, like the modpack itself
    QStringList archives;
    // By path in the instance folder, always with '/'
    QMap<QString, File> files;

    bool isEmpty() const
    {
        return archives.isEmpty() && files.isEmpty();
    }
};

QString filePath(const QString& instance_root);

// The URL without login data, empty if it isn't a remote one
QString cleanUrl(const QString& url);

// Empty if there is no record or it can't be read
Record load(const QString& instance_root);

// Hashes the downloaded files and writes the record into the staged instance.
// Entries of files that are still there are kept from an imported record, and
// from the instance that gets updated (if any).
bool write(const QString& staging_path, Record record,
           const QString& updated_instance_root = {});

}  // namespace DownloadRecord
