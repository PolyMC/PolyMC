#include "Version.h"

#include <QStringList>
#include <QRegularExpression>
#include <QRegularExpressionMatch>

#include <utility>

using namespace Qt::StringLiterals;

Version::Version(const QString& str) : m_string(str)
{
    parse();
}

bool Version::operator<(const Version& other) const
{
    if (m_era != other.m_era)
    {
        return m_era < other.m_era;
    }

    static const Section zeroSection(QStringLiteral("0"));
    const qsizetype size = qMax(m_sections.size(), other.m_sections.size());
    for (qsizetype i = 0; i < size; ++i)
    {
        const Section& sec1 =
            (i >= m_sections.size()) ? zeroSection : m_sections.at(i);
        const Section& sec2 =
            (i >= other.m_sections.size()) ? zeroSection : other.m_sections.at(i);
        if (sec1 != sec2)
        {
            return sec1 < sec2;
        }
    }

    return false;
}
bool Version::operator<=(const Version& other) const
{
    return !(other < *this);
}
bool Version::operator>(const Version& other) const
{
    return other < *this;
}
bool Version::operator>=(const Version& other) const
{
    return !(*this < other);
}
bool Version::operator==(const Version& other) const
{
    if (m_era != other.m_era)
    {
        return false;
    }

    static const Section zeroSection(QStringLiteral("0"));
    const qsizetype size = qMax(m_sections.size(), other.m_sections.size());
    for (qsizetype i = 0; i < size; ++i)
    {
        const Section& sec1 =
            (i >= m_sections.size()) ? zeroSection : m_sections.at(i);
        const Section& sec2 =
            (i >= other.m_sections.size()) ? zeroSection : other.m_sections.at(i);
        if (sec1 != sec2)
        {
            return false;
        }
    }

    return true;
}
bool Version::operator!=(const Version& other) const
{
    return !operator==(other);
}

bool Version::isPreAuthlib() const
{
    if (m_era < 0)
    {
        return true;
    }

    static const QRegularExpression snapshotRegex(uR"(^(\d{2})w(\d{2})[a-z]?$)"_s);
    const auto match = snapshotRegex.match(m_string.trimmed());
    if (match.hasMatch())
    {
        const int year = match.captured(1).toInt();
        const int week = match.captured(2).toInt();
        if (year < 13 || (year == 13 && week < 41))
        {
            return true;
        }
        return false;
    }

    static const Version authlibVersion(QStringLiteral("1.7.2"));
    return *this < authlibVersion;
}

void Version::parse()
{
    m_sections.clear();

    QString cleanStr = m_string.trimmed();
    if (cleanStr.startsWith(u"Minecraft "_s, Qt::CaseInsensitive))
    {
        cleanStr = cleanStr.mid(10).trimmed();
    }

    if (cleanStr.startsWith(u"rd-"_s, Qt::CaseInsensitive))
    {  // rubydung/cave game
        m_era = -5;
        cleanStr = cleanStr.mid(3);
    }
    else if (cleanStr.startsWith(u"c"_s, Qt::CaseInsensitive) &&
             cleanStr.length() > 1 && cleanStr[1].isDigit())
    {  // classic
        m_era = -4;
        cleanStr = cleanStr.mid(1);
    }
    else if (cleanStr.startsWith(u"in-"_s, Qt::CaseInsensitive))
    {  // indev
        m_era = -3;
        cleanStr = cleanStr.mid(3);
    }
    else if (cleanStr.startsWith(u"a"_s, Qt::CaseInsensitive) &&
             cleanStr.length() > 1 && cleanStr[1].isDigit())
    {  // alpha
        m_era = -2;
        cleanStr = cleanStr.mid(1);
    }
    else if (cleanStr.startsWith(u"b"_s, Qt::CaseInsensitive) &&
             cleanStr.length() > 1 && cleanStr[1].isDigit())
    {  // beta
        m_era = -1;
        cleanStr = cleanStr.mid(1);
    }
    else
    {  // official release
        m_era = 0;
    }

    QStringList parts = cleanStr.split(u'.');

    for (const auto& part : std::as_const(parts))
    {
        m_sections.append(Section(part));
    }
}
