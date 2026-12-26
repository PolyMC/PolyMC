#include "IconUtils.h"
#include "Logging.h"

#include "FileSystem.h"
#include <QDir>
#include <QDirIterator>
#include <QDebug>
#include <QTextStream>

#include <array>

using namespace Qt::StringLiterals;

namespace
{
constexpr std::array<QLatin1StringView, 6> g_valid_icon_extensions = {
    {"svg"_L1, "png"_L1, "ico"_L1, "gif"_L1, "jpg"_L1, "jpeg"_L1}};
}

namespace IconUtils
{

QString findBestIconIn(const QString& folder, const QString& key)
{
    int best_found = static_cast<int>(g_valid_icon_extensions.size());
    QString best_filename;

    QDirIterator it(folder, QDir::NoDotAndDotDot | QDir::Files,
                    QDirIterator::NoIteratorFlags);
    while (it.hasNext())
    {
        it.next();
        const auto file_info = it.fileInfo();

        if (file_info.completeBaseName() != key)
        {
            continue;
        }

        const auto extension = file_info.suffix();

        for (int i = 0; i < best_found; i++)
        {
            if (extension == g_valid_icon_extensions[i])
            {
                best_found = i;
                qCDebug(lcLauncher) << i << " : " << file_info.fileName();
                best_filename = file_info.fileName();
            }
        }
    }
    if (best_filename.isEmpty())
    {
        return QString();
    }
    return FS::pathCombine(folder, best_filename);
}

QString getIconFilter()
{
    QString out;
    QTextStream stream(&out);
    stream << '(';
    for (size_t i = 0; i < g_valid_icon_extensions.size() - 1; i++)
    {
        if (i > 0)
        {
            stream << " ";
        }
        stream << "*." << g_valid_icon_extensions[i];
    }
    stream << " *."
           << g_valid_icon_extensions[g_valid_icon_extensions.size() - 1];
    stream << ')';
    return out;
}

}  // namespace IconUtils
