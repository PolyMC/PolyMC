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

bool Version::operator<(const Version& other) const noexcept
{
    if (m_era != other.m_era)
    {
        return m_era < other.m_era;
    }

    static const Section zero_section(QStringLiteral("0"));
    const qsizetype size = qMax(m_sections.size(), other.m_sections.size());
    for (qsizetype i = 0; i < size; ++i)
    {
        const Section& first_section =
            (i >= m_sections.size()) ? zero_section : m_sections.at(i);
        const Section& second_section = (i >= other.m_sections.size())
                                            ? zero_section
                                            : other.m_sections.at(i);
        if (first_section != second_section)
        {
            return first_section < second_section;
        }
    }

    return false;
}
bool Version::operator<=(const Version& other) const noexcept
{
    return !(other < *this);
}
bool Version::operator>(const Version& other) const noexcept
{
    return other < *this;
}
bool Version::operator>=(const Version& other) const noexcept
{
    return !(*this < other);
}
bool Version::operator==(const Version& other) const noexcept
{
    if (m_era != other.m_era)
    {
        return false;
    }

    static const Section zero_section(QStringLiteral("0"));
    const qsizetype size = qMax(m_sections.size(), other.m_sections.size());
    for (qsizetype i = 0; i < size; ++i)
    {
        const Section& first_section =
            (i >= m_sections.size()) ? zero_section : m_sections.at(i);
        const Section& second_section = (i >= other.m_sections.size())
                                            ? zero_section
                                            : other.m_sections.at(i);
        if (first_section != second_section)
        {
            return false;
        }
    }

    return true;
}
bool Version::operator!=(const Version& other) const noexcept
{
    return !operator==(other);
}

bool Version::isPreAuthlib() const
{
    if (m_era < 0)
    {
        return true;
    }

    static const QRegularExpression snapshot_regex(
        uR"(^(\d{2})w(\d{2})[a-z]?$)"_s);
    const auto match = snapshot_regex.match(m_string.trimmed());
    if (match.hasMatch())
    {
        const int year = match.captured(1).toInt();
        const int week = match.captured(2).toInt();
        return year < 13 || (year == 13 && week < 41);
    }

    static const Version authlib_version(QStringLiteral("1.7.2"));
    return *this < authlib_version;
}

void Version::parse()
{
    m_sections.clear();

    QString clean_string = m_string.trimmed();
    if (clean_string.startsWith(u"Minecraft "_s, Qt::CaseInsensitive))
    {
        clean_string = clean_string.mid(10).trimmed();
    }

    if (clean_string.startsWith(u"rd-"_s, Qt::CaseInsensitive))
    {  // rubydung/cave game
        m_era = -5;
        clean_string = clean_string.mid(3);
    }
    else if (clean_string.startsWith(u"c"_s, Qt::CaseInsensitive) &&
             clean_string.length() > 1 && clean_string[1].isDigit())
    {  // classic
        m_era = -4;
        clean_string = clean_string.mid(1);
    }
    else if (clean_string.startsWith(u"in-"_s, Qt::CaseInsensitive))
    {  // indev
        m_era = -3;
        clean_string = clean_string.mid(3);
    }
    else if (clean_string.startsWith(u"a"_s, Qt::CaseInsensitive) &&
             clean_string.length() > 1 && clean_string[1].isDigit())
    {  // alpha
        m_era = -2;
        clean_string = clean_string.mid(1);
    }
    else if (clean_string.startsWith(u"b"_s, Qt::CaseInsensitive) &&
             clean_string.length() > 1 && clean_string[1].isDigit())
    {  // beta
        m_era = -1;
        clean_string = clean_string.mid(1);
    }
    else
    {  // official release
        m_era = 0;
    }

    const QStringList parts = clean_string.split(u'.');

    for (const auto& part : std::as_const(parts))
    {
        m_sections.append(Section(part));
    }
}
