#pragma once

#include <QString>

// NOTE: apparently the GNU C library pollutes the global namespace with
// these... undef them.
#ifdef major
#undef major
#endif
#ifdef minor
#undef minor
#endif

class JavaVersion
{
    friend class JavaVersionTest;

public:
    JavaVersion() noexcept = default;
    JavaVersion(const QString& rhs);

    JavaVersion& operator=(const QString& rhs);

    bool operator<(const JavaVersion& rhs) const noexcept;
    bool operator==(const JavaVersion& rhs) const noexcept;
    bool operator>(const JavaVersion& rhs) const noexcept;

    bool requiresPermGen() const noexcept;

    // Java 8 and below runtimes tend to have issues w/ forge,
    // and SHA1 is disabled
    bool requiresSecBypass() const noexcept;

    QString toString() const noexcept;

    int major() const noexcept
    {
        return m_major;
    }
    int minor() const noexcept
    {
        return m_minor;
    }
    int security() const noexcept
    {
        return m_security;
    }

private:
    QString m_string;
    int m_major = 0;
    int m_minor = 0;
    int m_security = 0;
    bool m_parseable = false;
    QString m_prerelease;
};

Q_DECLARE_TYPEINFO(JavaVersion, Q_RELOCATABLE_TYPE);
