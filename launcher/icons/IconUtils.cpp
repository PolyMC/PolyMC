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
constexpr std::array<QLatin1StringView, 6> validIconExtensions = {
    {"svg"_L1, "png"_L1, "ico"_L1, "gif"_L1, "jpg"_L1, "jpeg"_L1}};
}

namespace IconUtils
{

QString findBestIconIn(const QString& folder, const QString& iconKey)
{
    int best_found = static_cast<int>(validIconExtensions.size());
    QString best_filename;

    QDirIterator it(folder, QDir::NoDotAndDotDot | QDir::Files,
                    QDirIterator::NoIteratorFlags);
    while (it.hasNext())
    {
        it.next();
        auto fileInfo = it.fileInfo();

        if (fileInfo.completeBaseName() != iconKey)
        {
            continue;
        }

        auto extension = fileInfo.suffix();

        for (int i = 0; i < best_found; i++)
        {
            if (extension == validIconExtensions[i])
            {
                best_found = i;
                qCDebug(lcLauncher) << i << " : " << fileInfo.fileName();
                best_filename = fileInfo.fileName();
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
    for (size_t i = 0; i < validIconExtensions.size() - 1; i++)
    {
        if (i > 0)
        {
            stream << " ";
        }
        stream << "*." << validIconExtensions[i];
    }
    stream << " *." << validIconExtensions[validIconExtensions.size() - 1];
    stream << ')';
    return out;
}

}  // namespace IconUtils
