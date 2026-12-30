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

    static const Section zero_section(u"0");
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

    static const Section zero_section(u"0");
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

namespace
{
bool parseSnapshot(QStringView text, int& year, int& week)
{
    static const QRegularExpression snapshot_regex(
        uR"(^(\d{2})w(\d{2})[a-z]?$)"_s);
    const auto match = snapshot_regex.matchView(text.trimmed());
    if (!match.hasMatch())
    {
        return false;
    }
    year = match.capturedView(1).toInt();
    week = match.capturedView(2).toInt();
    return true;
}
}  // namespace

bool Version::isPreAuthlib() const
{
    if (m_era < 0)
    {
        return true;
    }

    int year = 0;
    int week = 0;
    if (parseSnapshot(m_string, year, week))
    {
        return year < 13 || (year == 13 && week < 41);
    }

    static const Version authlib_version(QStringLiteral("1.7.2"));
    return *this < authlib_version;
}

bool Version::supportsFabricOrQuilt() const
{
    if (m_string.trimmed().isEmpty() || m_era < 0)
    {
        return false;
    }

    int year = 0;
    int week = 0;
    if (parseSnapshot(m_string, year, week))
    {
        return year > 18 || (year == 18 && week >= 43);
    }

    static const Version min_version(QStringLiteral("1.14"));
    return *this >= min_version;
}

bool Version::supportsNeoForge() const
{
    if (m_string.trimmed().isEmpty() || m_era < 0)
    {
        return false;
    }

    int year = 0;
    int week = 0;
    if (parseSnapshot(m_string, year, week))
    {
        return year > 23 || (year == 23 && week >= 31);
    }

    static const Version min_version(QStringLiteral("1.20.1"));
    return *this >= min_version;
}

bool Version::supportsLiteLoader() const
{
    if (m_string.trimmed().isEmpty() || m_era < 0)
    {
        return false;
    }

    int year = 0;
    int week = 0;
    if (parseSnapshot(m_string, year, week))
    {
        return false;
    }

    static const Version max_version(QStringLiteral("1.12.2"));
    return *this <= max_version;
}

void Version::parse()
{
    m_sections.clear();

    QStringView clean = QStringView{m_string}.trimmed();
    if (clean.startsWith("Minecraft "_L1, Qt::CaseInsensitive))
    {
        clean = clean.sliced(10).trimmed();
    }

    if (clean.startsWith("rd-"_L1, Qt::CaseInsensitive))
    {  // rubydung/cave game
        m_era = -5;
        clean = clean.sliced(3);
    }
    else if (clean.startsWith(u'c', Qt::CaseInsensitive) && clean.size() > 1 &&
             clean[1].isDigit())
    {  // classic
        m_era = -4;
        clean = clean.sliced(1);
    }
    else if (clean.startsWith("in-"_L1, Qt::CaseInsensitive))
    {  // indev
        m_era = -3;
        clean = clean.sliced(3);
    }
    else if (clean.startsWith(u'a', Qt::CaseInsensitive) && clean.size() > 1 &&
             clean[1].isDigit())
    {  // alpha
        m_era = -2;
        clean = clean.sliced(1);
    }
    else if (clean.startsWith(u'b', Qt::CaseInsensitive) && clean.size() > 1 &&
             clean[1].isDigit())
    {  // beta
        m_era = -1;
        clean = clean.sliced(1);
    }
    else
    {  // official release
        m_era = 0;
    }

    for (const QStringView part : clean.tokenize(u'.'))
    {
        m_sections.append(Section(part));
    }
}
