#include "MMCStrings.h"
#include "MinMax.h"

#include <QCoreApplication>
#include <QStringList>
#include <QStringView>

#include <algorithm>

namespace
{
constexpr qint64 k_kib = 1024;
constexpr qint64 k_mib = 1024 * 1024;

QChar charAt(QStringView text, qsizetype index) noexcept
{
    return index < text.size() ? text.at(index) : QChar();
}
}  // namespace

int Strings::naturalCompare(QStringView s1, QStringView s2,
                            Qt::CaseSensitivity cs) noexcept
{
    const qsizetype len1 = s1.size();
    const qsizetype len2 = s2.size();
    qsizetype i1 = 0;
    qsizetype i2 = 0;

    while (i1 < len1 || i2 < len2)
    {
        while (i1 < len1 && s1.at(i1).isSpace())
        {
            ++i1;
        }
        while (i2 < len2 && s2.at(i2).isSpace())
        {
            ++i2;
        }

        QChar c1 = charAt(s1, i1);
        QChar c2 = charAt(s2, i2);

        if (c1.isDigit() && c2.isDigit())
        {
            while (i1 < len1 && s1.at(i1).digitValue() == 0)
            {
                ++i1;
            }
            while (i2 < len2 && s2.at(i2).digitValue() == 0)
            {
                ++i2;
            }

            qsizetype d1 = i1;
            qsizetype d2 = i2;
            int first_diff = 0;
            while (true)
            {
                const QChar a = charAt(s1, d1);
                const QChar b = charAt(s2, d2);
                const bool dig1 = a.isDigit();
                const bool dig2 = b.isDigit();
                if (!dig1 && !dig2)
                {
                    break;
                }
                if (!dig1)
                {
                    return -1;
                }
                if (!dig2)
                {
                    return 1;
                }
                if (first_diff == 0)
                {
                    const int v1 = a.digitValue();
                    const int v2 = b.digitValue();
                    if (v1 != v2)
                    {
                        first_diff = (v1 < v2) ? -1 : 1;
                    }
                }
                ++d1;
                ++d2;
            }
            if (first_diff != 0)
            {
                return first_diff;
            }
            i1 = d1;
            i2 = d2;
            continue;
        }

        if (i1 >= len1 || i2 >= len2)
        {
            return i1 >= len1 ? (i2 >= len2 ? 0 : -1) : 1;
        }

        if (cs == Qt::CaseInsensitive)
        {
            c1 = c1.toCaseFolded();
            c2 = c2.toCaseFolded();
        }
        if (c1 != c2)
        {
            const int cmp = QString::localeAwareCompare(QStringView(&c1, 1),
                                                        QStringView(&c2, 1));
            if (cmp != 0)
            {
                return cmp < 0 ? -1 : 1;
            }
            return c1 < c2 ? -1 : 1;
        }
        ++i1;
        ++i2;
    }

    return s1.compare(s2, cs);
}

QString Strings::formatCount(qint64 value) noexcept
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

QString Strings::formatByteSize(qint64 bytes) noexcept
{
    if (bytes < 0)
    {
        bytes = 0;
    }
    if (bytes >= k_mib)
    {
        const qint64 rounded = (bytes + k_mib / 2) / k_mib;
        const qint64 mib = PMC_MAX(qint64{1}, rounded);
        return QStringLiteral("%1 MiB").arg(formatCount(mib));
    }
    if (bytes >= k_kib)
    {
        const qint64 rounded = (bytes + k_kib / 2) / k_kib;
        const qint64 kib = PMC_MAX(qint64{1}, rounded);
        return QStringLiteral("%1 KiB").arg(formatCount(kib));
    }
    return QStringLiteral("%1 B").arg(formatCount(bytes));
}

QString Strings::formatByteProgress(qint64 current, qint64 total) noexcept
{
    if (total <= 0)
    {
        return {};
    }
    const qint64 clamped = std::clamp<qint64>(current, 0, total);
    if (total >= k_mib)
    {
        const qint64 rounded = (total + k_mib / 2) / k_mib;
        const qint64 tot_mib = PMC_MAX(qint64{1}, rounded);
        const qint64 cur_mib =
            clamped >= total ? tot_mib
                             : std::clamp<qint64>(clamped / k_mib, 0, tot_mib);
        return QStringLiteral("%1 / %2 MiB")
            .arg(formatCount(cur_mib), formatCount(tot_mib));
    }
    if (total >= k_kib)
    {
        const qint64 rounded = (total + k_kib / 2) / k_kib;
        const qint64 tot_kib = PMC_MAX(qint64{1}, rounded);
        const qint64 cur_kib =
            clamped >= total ? tot_kib
                             : std::clamp<qint64>(clamped / k_kib, 0, tot_kib);
        return QStringLiteral("%1 / %2 KiB")
            .arg(formatCount(cur_kib), formatCount(tot_kib));
    }
    return QStringLiteral("%1 / %2 B")
        .arg(formatCount(clamped), formatCount(total));
}

QString Strings::formatItemProgress(qint64 done, qint64 total) noexcept
{
    if (total <= 0)
    {
        return {};
    }
    const qint64 clamped = std::clamp<qint64>(done, 0, total);
    return QCoreApplication::translate("Strings", "%1 / %2 files")
        .arg(formatCount(clamped), formatCount(total));
}

QString Strings::formatTransferSpeed(qint64 speed) noexcept
{
    if (speed <= 0)
    {
        return {};
    }
    if (speed >= k_mib)
    {
        const qint64 rounded = (speed + k_mib / 2) / k_mib;
        const qint64 mib = PMC_MAX(qint64{1}, rounded);
        return QStringLiteral("%1 MiB/s").arg(formatCount(mib));
    }
    if (speed >= k_kib)
    {
        const qint64 rounded = (speed + k_kib / 2) / k_kib;
        const qint64 kib = PMC_MAX(qint64{1}, rounded);
        return QStringLiteral("%1 KiB/s").arg(formatCount(kib));
    }
    return QStringLiteral("%1 B/s").arg(formatCount(speed));
}

QString Strings::formatTransferDetails(qint64 done, qint64 total,
                                       qint64 transferred, qint64 capacity,
                                       qint64 speed) noexcept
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
                done == 1 ? QCoreApplication::translate("Strings", "1 file")
                          : QCoreApplication::translate("Strings", "%1 files")
                                .arg(formatCount(done)));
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

QString Strings::formatTransferStatus(QStringView prefix, qint64 count,
                                      QStringView singular, QStringView plural,
                                      qint64 capacity) noexcept
{
    QString text = prefix.toString();
    if (count > 0 && !singular.isEmpty())
    {
        const QStringView noun =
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
        text += QCoreApplication::translate("Strings", "%1 total")
                    .arg(formatByteSize(capacity));
    }
    return text;
}
