#include "MMCStrings.h"

#include <QCollator>
#include <QLocale>
#include <QStringList>

#include <algorithm>

namespace
{
constexpr qint64 k_kib = 1024;
constexpr qint64 k_mib = 1024 * 1024;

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

QString Strings::formatCount(qint64 value)
{
    if (value < 0)
    {
        value = 0;
    }
    QString digits = QString::number(value);
    for (qsizetype i = digits.size() - 3; i > 0; i -= 3)
    {
        digits.insert(i, QLatin1Char(','));
    }
    return digits;
}

QString Strings::formatByteSize(qint64 bytes)
{
    if (bytes < 0)
    {
        bytes = 0;
    }
    if (bytes >= k_mib)
    {
        const qint64 mib = std::max<qint64>(1, (bytes + k_mib / 2) / k_mib);
        return QStringLiteral("%1 MiB").arg(formatCount(mib));
    }
    if (bytes >= k_kib)
    {
        const qint64 kib = std::max<qint64>(1, (bytes + k_kib / 2) / k_kib);
        return QStringLiteral("%1 KiB").arg(formatCount(kib));
    }
    return QStringLiteral("%1 B").arg(formatCount(bytes));
}

QString Strings::formatByteProgress(qint64 current, qint64 total)
{
    if (total <= 0)
    {
        return {};
    }
    const qint64 clamped = std::clamp<qint64>(current, 0, total);
    if (total >= k_mib)
    {
        const qint64 tot_mib = std::max<qint64>(1, (total + k_mib / 2) / k_mib);
        const qint64 cur_mib =
            clamped >= total ? tot_mib
                             : std::clamp<qint64>(clamped / k_mib, 0, tot_mib);
        return QStringLiteral("%1 / %2 MiB")
            .arg(formatCount(cur_mib), formatCount(tot_mib));
    }
    if (total >= k_kib)
    {
        const qint64 tot_kib = std::max<qint64>(1, (total + k_kib / 2) / k_kib);
        const qint64 cur_kib =
            clamped >= total ? tot_kib
                             : std::clamp<qint64>(clamped / k_kib, 0, tot_kib);
        return QStringLiteral("%1 / %2 KiB")
            .arg(formatCount(cur_kib), formatCount(tot_kib));
    }
    return QStringLiteral("%1 / %2 B")
        .arg(formatCount(clamped), formatCount(total));
}

QString Strings::formatItemProgress(qint64 done, qint64 total)
{
    if (total <= 0)
    {
        return {};
    }
    const qint64 clamped = std::clamp<qint64>(done, 0, total);
    return QStringLiteral("%1 / %2 files")
        .arg(formatCount(clamped), formatCount(total));
}

QString Strings::formatTransferSpeed(qint64 speed)
{
    if (speed <= 0)
    {
        return {};
    }
    if (speed >= k_mib)
    {
        const qint64 mib = std::max<qint64>(1, (speed + k_mib / 2) / k_mib);
        return QStringLiteral("%1 MiB/s").arg(formatCount(mib));
    }
    if (speed >= k_kib)
    {
        const qint64 kib = std::max<qint64>(1, (speed + k_kib / 2) / k_kib);
        return QStringLiteral("%1 KiB/s").arg(formatCount(kib));
    }
    return QStringLiteral("%1 B/s").arg(formatCount(speed));
}

QString Strings::formatTransferDetails(qint64 done, qint64 total,
                                       qint64 transferred, qint64 capacity,
                                       qint64 speed)
{
    QStringList parts;
    if (capacity > 0)
    {
        if (total > 1)
        {
            parts.append(formatItemProgress(done, total));
        }
        if (speed > 0)
        {
            parts.append(formatTransferSpeed(speed));
        }
    }
    else
    {
        if (total <= 0 && done > 0)
        {
            parts.append(
                done == 1 ? QStringLiteral("1 file")
                          : QStringLiteral("%1 files").arg(formatCount(done)));
        }
        if (transferred > 0)
        {
            parts.append(formatByteSize(transferred));
        }
        if (speed > 0)
        {
            parts.append(formatTransferSpeed(speed));
        }
    }
    return parts.join(QStringLiteral(", "));
}

QString Strings::formatTransferStatus(const QString& prefix, qint64 count,
                                      const QString& singular,
                                      const QString& plural, qint64 capacity)
{
    QString text = prefix;
    if (count > 0 && !singular.isEmpty())
    {
        const QString& noun =
            (count == 1 || plural.isEmpty()) ? singular : plural;
        if (!text.isEmpty())
        {
            text += QLatin1Char(' ');
        }
        text += QStringLiteral("%1 %2").arg(formatCount(count), noun);
    }
    if (capacity > 0)
    {
        if (!text.isEmpty())
        {
            text += QStringLiteral(", ");
        }
        text += QStringLiteral("%1 total").arg(formatByteSize(capacity));
    }
    return text;
}
