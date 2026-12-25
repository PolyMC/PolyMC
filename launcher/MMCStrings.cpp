#include "MMCStrings.h"

#include <QCollator>
#include <QLocale>
#include <QStringList>
#include <QUrl>

namespace
{
QCollator makeCollator(Qt::CaseSensitivity sensitivity)
{
    QLocale locale = QLocale().collation();
    if (locale.language() == QLocale::C)
    {
        locale = QLocale(QLocale::English, QLocale::UnitedStates);
    }
    QCollator collator(locale);
    collator.setNumericMode(true);
    collator.setCaseSensitivity(sensitivity);
    return collator;
}
}  // namespace

int Strings::naturalCompare(const QString& s1, const QString& s2,
                            Qt::CaseSensitivity cs)
{
    if (cs == Qt::CaseSensitive)
    {
        thread_local const QCollator collator = makeCollator(Qt::CaseSensitive);
        return collator.compare(s1, s2);
    }
    thread_local const QCollator collator = makeCollator(Qt::CaseInsensitive);
    return collator.compare(s1, s2);
}

QString Strings::formatByteSize(qint64 bytes)
{
    if (bytes < 0)
    {
        bytes = 0;
    }

    constexpr double kib = 1024.0;
    constexpr double mib = kib * 1024.0;
    constexpr double gib = mib * 1024.0;

    if (bytes < 1024)
    {
        return QStringLiteral("%1 B").arg(bytes);
    }
    const double value = static_cast<double>(bytes);
    if (value < mib)
    {
        return QStringLiteral("%1 KiB").arg(value / kib, 0, 'f', 1);
    }
    if (value < gib)
    {
        return QStringLiteral("%1 MiB").arg(value / mib, 0, 'f', 1);
    }
    return QStringLiteral("%1 GiB").arg(value / gib, 0, 'f', 2);
}

QString Strings::formatTransferSpeed(qint64 speed)
{
    if (speed <= 0)
    {
        return {};
    }
    return formatByteSize(speed) + QStringLiteral("/s");
}

QString Strings::displayNameFromUrlOrText(const QString& text)
{
    if (text.isEmpty())
    {
        return {};
    }
    const qsizetype sep = text.lastIndexOf(QStringLiteral(" \u2014 "));
    if (sep >= 0)
    {
        return displayNameFromUrlOrText(text.mid(sep + 3));
    }
    if (text.startsWith(QLatin1String("http://"), Qt::CaseInsensitive) ||
        text.startsWith(QLatin1String("https://"), Qt::CaseInsensitive))
    {
        const QUrl url(text);
        if (url.isValid())
        {
            const QString filename = url.fileName();
            if (!filename.isEmpty() && filename.contains('.'))
            {
                return QUrl::fromPercentEncoding(filename.toUtf8());
            }
            const QString path = url.path();
            if (!url.host().isEmpty())
            {
                return path.isEmpty() ? url.host() : url.host() + path;
            }
        }
    }
    return text;
}

QString Strings::formatTransferDetails(qint64 done, qint64 total,
                                       qint64 transferred, qint64 capacity,
                                       qint64 speed, const QString& label)
{
    QStringList parts;
    if (total > 1)
    {
        parts.append(QStringLiteral("%1 / %2").arg(done).arg(total));
    }
    if (capacity > 0)
    {
        const qint64 shown = transferred > capacity ? capacity : transferred;
        parts.append(QStringLiteral("%1 / %2").arg(formatByteSize(shown),
                                                   formatByteSize(capacity)));
    }
    else if (transferred > 0)
    {
        parts.append(formatByteSize(transferred));
    }
    if (speed > 0)
    {
        parts.append(formatTransferSpeed(speed));
    }

    QString result = parts.join(QStringLiteral(" \u2022 "));
    if (!label.isEmpty())
    {
        if (!result.isEmpty())
        {
            result += QStringLiteral(" \u2014 ");
        }
        result += label;
    }
    return result;
}
