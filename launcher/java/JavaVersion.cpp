#include "JavaVersion.h"
#include <MMCStrings.h>

#include <QAnyStringView>
#include <QRegularExpression>
#include <QString>
#include <QStringView>

using namespace Qt::StringLiterals;

namespace
{
int getCapturedInteger(const QRegularExpressionMatch& match,
                       QAnyStringView what)
{
    const QStringView captured = match.capturedView(what);
    if (captured.isEmpty())
    {
        return 0;
    }
    return captured.toInt();
}
}  // namespace

JavaVersion& JavaVersion::operator=(const QString& rhs)
{
    m_string = rhs;

    static const QRegularExpression old_pattern(
        u"^1[.](?<major>[0-9]+)([.](?<minor>[0-9]+))?(_(?<security>[0-9]+)?)?"
        "(-(?<prerelease>[a-zA-Z0-9]+))?"_s);
    static const QRegularExpression new_pattern(
        u"^(?<major>[0-9]+)([.](?<minor>[0-9]+))?([.](?<security>[0-9]+))?(-("
        "?<prerelease>[a-zA-Z0-9]+))?"_s);
    const QRegularExpression& pattern =
        rhs.startsWith("1."_L1) ? old_pattern : new_pattern;

    const auto match = pattern.matchView(m_string);
    m_parseable = match.hasMatch();
    m_major = getCapturedInteger(match, "major"_L1);
    m_minor = getCapturedInteger(match, "minor"_L1);
    m_security = getCapturedInteger(match, "security"_L1);
    m_prerelease = match.captured("prerelease"_L1);
    return *this;
}

JavaVersion::JavaVersion(const QString& rhs)
{
    operator=(rhs);
}

QString JavaVersion::toString() const noexcept
{
    return m_string;
}

bool JavaVersion::requiresPermGen() const noexcept
{
    if (m_parseable)
    {
        return m_major < 8;
    }
    return true;
}

bool JavaVersion::requiresSecBypass() const noexcept
{
    if (m_parseable)
    {
        return m_major <= 8;
    }
    return true;
}

bool JavaVersion::operator<(const JavaVersion& rhs) const noexcept
{
    if (m_parseable != rhs.m_parseable)
    {
        return !m_parseable;
    }
    if (m_parseable)
    {
        if (m_major < rhs.m_major)
        {
            return true;
        }
        if (m_major > rhs.m_major)
        {
            return false;
        }
        if (m_minor < rhs.m_minor)
        {
            return true;
        }
        if (m_minor > rhs.m_minor)
        {
            return false;
        }
        if (m_security < rhs.m_security)
        {
            return true;
        }
        if (m_security > rhs.m_security)
        {
            return false;
        }

        // everything else being equal, consider prerelease status
        const bool this_prerelease = !m_prerelease.isEmpty();
        const bool rhs_prerelease = !rhs.m_prerelease.isEmpty();
        if (this_prerelease && !rhs_prerelease)
        {
            // this is a prerelease and the other one isn't -> lesser
            return true;
        }
        else if (!this_prerelease && rhs_prerelease)
        {
            // this isn't a prerelease and the other one is -> greater
            return false;
        }
        else if (this_prerelease && rhs_prerelease)
        {
            // both are prereleases - use natural compare...
            return Strings::naturalCompare(m_prerelease, rhs.m_prerelease,
                                           Qt::CaseSensitive) < 0;
        }
        // neither is prerelease, so they are the same -> this cannot be less
        // than rhs
        return false;
    }
    else
    {
        return Strings::naturalCompare(m_string, rhs.m_string,
                                       Qt::CaseSensitive) < 0;
    }
}

bool JavaVersion::operator==(const JavaVersion& rhs) const noexcept
{
    if (m_parseable != rhs.m_parseable)
    {
        return false;
    }
    if (m_parseable)
    {
        return m_major == rhs.m_major && m_minor == rhs.m_minor &&
               m_security == rhs.m_security && m_prerelease == rhs.m_prerelease;
    }
    return m_string == rhs.m_string;
}

bool JavaVersion::operator>(const JavaVersion& rhs) const noexcept
{
    return rhs < *this;
}
