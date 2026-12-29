#include "OverrideUtils.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include "FileSystem.h"
#include "Logging.h"

using namespace Qt::StringLiterals;

namespace Override
{

void createOverrides(const QString& name, const QString& parent,
                     const QString& path)
{
    const QString file_path(FS::pathCombine(parent, name + u".txt"_s));
    QByteArray content;

    const QDir override_dir(path);
    QDirIterator override_iterator(
        path, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
        QDirIterator::Subdirectories);
    while (override_iterator.hasNext())
    {
        const auto override_file_path = override_iterator.next();
        if (override_iterator.fileInfo().isFile())
        {
            // Absolute path with temp directory -> relative path
            // (relative to the overrides folder itself: splitting at its name
            // breaks when the name appears anywhere else in the path, or when
            // the folder is called something else)
            const auto relative_path =
                override_dir.relativeFilePath(override_file_path);

            content.append(relative_path.toUtf8());
            content.append('\n');
        }
    }

    if (const auto res = FS::write(file_path, content); !res)
    {
        qCWarning(lcModPlatform) << res.error();
    }
}

QStringList readOverrides(const QString& name, const QString& parent)
{
    const QString file_path(FS::pathCombine(parent, name + u".txt"_s));

    QFile file(file_path);
    if (!file.open(QFile::ReadOnly))
    {
        return {};
    }

    QStringList previous_overrides;

    while (!file.atEnd())
    {
        const auto entry = QString::fromUtf8(file.readLine()).trimmed();
        if (!entry.isEmpty())
        {
            previous_overrides.append(entry);
        }
    }

    file.close();

    return previous_overrides;
}

}  // namespace Override
