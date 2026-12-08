#include "OverrideUtils.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include "FileSystem.h"

namespace Override
{

void createOverrides(const QString& name, const QString& parent_folder,
                     const QString& override_path)
{
    QString file_path(FS::PathCombine(parent_folder, name + ".txt"));
    FS::ensureFilePathExists(file_path);

    QFile file(file_path);
    if (!file.open(QFile::WriteOnly | QFile::Truncate))
    {
        return;
    }

    QDir override_dir(override_path);
    QDirIterator override_iterator(
        override_path, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
        QDirIterator::Subdirectories);
    while (override_iterator.hasNext())
    {
        auto override_file_path = override_iterator.next();
        if (override_iterator.fileInfo().isFile())
        {
            // Absolute path with temp directory -> relative path
            // (relative to the overrides folder itself: splitting at its name
            // breaks when the name appears anywhere else in the path, or when
            // the folder is called something else)
            override_file_path =
                override_dir.relativeFilePath(override_file_path);

            file.write(override_file_path.toUtf8());
            file.write("\n");
        }
    }

    file.close();
}

QStringList readOverrides(const QString& name, const QString& parent_folder)
{
    QString file_path(FS::PathCombine(parent_folder, name + ".txt"));

    QFile file(file_path);
    if (!file.open(QFile::ReadOnly))
    {
        return {};
    }

    QStringList previous_overrides;

    while (!file.atEnd())
    {
        auto entry = QString::fromUtf8(file.readLine()).trimmed();
        if (!entry.isEmpty())
        {
            previous_overrides.append(entry);
        }
    }

    file.close();

    return previous_overrides;
}

}  // namespace Override
