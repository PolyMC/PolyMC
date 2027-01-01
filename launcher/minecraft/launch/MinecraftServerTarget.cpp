/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "MinecraftServerTarget.h"

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QHostAddress>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace MinecraftServerTargetDetail
{
constexpr quint16 k_default_minecraft_port = 25565;

bool isAsciiDigit(QChar ch) noexcept
{
    return ch >= u'0' && ch <= u'9';
}

bool isAsciiAlphaNum(QChar ch) noexcept
{
    return (ch >= u'a' && ch <= u'z') || (ch >= u'A' && ch <= u'Z') ||
           isAsciiDigit(ch);
}

bool isSafeIpv6ZoneChar(QChar ch) noexcept
{
    return isAsciiAlphaNum(ch) || ch == u'-' || ch == u'.' || ch == u'_' ||
           ch == u'~';
}

bool containsWhitespaceOrControl(QStringView input) noexcept
{
    for (const QChar ch : input)
    {
        const char16_t code = ch.unicode();
        if (code <= 0x20 || (code >= 0x7f && code <= 0x9f) || ch.isSpace())
        {
            return true;
        }
    }
    return false;
}

Result<quint16> parseStrictPort(QStringView port_view)
{
    if (port_view.isEmpty())
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "Server port cannot be empty."));
    }
    if (port_view.startsWith(u'0') || port_view.size() > 5)
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget",
            "Server port must be a number between 1 and 65535."));
    }
    unsigned int value = 0;
    for (const QChar ch : port_view)
    {
        if (!isAsciiDigit(ch))
        {
            return Unexpected(QCoreApplication::translate(
                "MinecraftServerTarget",
                "Server port must be a number between 1 and 65535."));
        }
        value = value * 10U + static_cast<unsigned int>(ch.unicode() - u'0');
    }
    if (value < 1U || value > 65535U)
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget",
            "Server port must be a number between 1 and 65535."));
    }
    return static_cast<quint16>(value);
}

bool isStrictIpv4Address(QStringView host) noexcept
{
    int octet_count = 0;
    qsizetype pos = 0;
    while (pos < host.size())
    {
        if (octet_count == 4)
        {
            return false;
        }
        qsizetype dot = host.indexOf(u'.', pos);
        const QStringView part =
            dot < 0 ? host.sliced(pos) : host.sliced(pos, dot - pos);
        if (part.isEmpty() || part.size() > 3)
        {
            return false;
        }
        if (part.size() > 1 && part.startsWith(u'0'))
        {
            return false;
        }
        unsigned int value = 0;
        for (const QChar ch : part)
        {
            if (!isAsciiDigit(ch))
            {
                return false;
            }
            value = value * 10U + static_cast<unsigned int>(ch.unicode() - u'0');
        }
        if (value > 255U)
        {
            return false;
        }
        ++octet_count;
        if (dot < 0)
        {
            break;
        }
        pos = dot + 1;
        if (pos == host.size())
        {
            return false;
        }
    }
    return octet_count == 4;
}

bool isStrictAsciiHostname(QStringView host) noexcept
{
    QStringView effective = host;
    if (effective.size() > 1 && effective.endsWith(u'.'))
    {
        effective.chop(1);
    }
    if (effective.isEmpty() || effective.size() > 253)
    {
        return false;
    }

    bool last_label_all_digits = false;
    qsizetype pos = 0;
    while (pos <= effective.size())
    {
        const qsizetype dot = effective.indexOf(u'.', pos);
        const QStringView label =
            dot < 0 ? effective.sliced(pos) : effective.sliced(pos, dot - pos);
        if (label.isEmpty() || label.size() > 63)
        {
            return false;
        }
        if (label.front() == u'-' || label.back() == u'-')
        {
            return false;
        }
        bool all_digits = true;
        for (const QChar ch : label)
        {
            if (!isAsciiAlphaNum(ch) && ch != u'-' && ch != u'_')
            {
                return false;
            }
            if (!isAsciiDigit(ch))
            {
                all_digits = false;
            }
        }
        last_label_all_digits = all_digits;
        if (dot < 0)
        {
            break;
        }
        pos = dot + 1;
    }
    // RFC 1123 / RFC 3696: the top-level / sole label cannot be all-numeric.
    // This also rejects malformed IPv4 literals like "999.999.999.999" or "1.2.3".
    return !last_label_all_digits;
}

bool isStrictHostname(QStringView host)
{
    const QByteArray ace = QUrl::toAce(host.toString());
    if (ace.isEmpty())
    {
        return false;
    }
    return isStrictAsciiHostname(QString::fromLatin1(ace));
}

Result<MinecraftServerTarget> parseStrictBracketedIpv6(QStringView input)
{
    const qsizetype closing = input.indexOf(u']');
    if (closing < 0)
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget",
            "IPv6 server address is missing a closing ']'."));
    }

    const QStringView ipv6_view = input.sliced(1, closing - 1);
    const QStringView rest = input.sliced(closing + 1);
    if (ipv6_view.isEmpty())
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "IPv6 server address cannot be empty."));
    }

    QStringView ip_only = ipv6_view;
    const qsizetype percent = ipv6_view.indexOf(u'%');
    if (percent >= 0)
    {
        ip_only = ipv6_view.first(percent);
        const QStringView zone = ipv6_view.sliced(percent + 1);
        if (ip_only.isEmpty() || zone.isEmpty())
        {
            return Unexpected(QCoreApplication::translate(
                "MinecraftServerTarget", "Invalid IPv6 server address."));
        }
        for (const QChar ch : zone)
        {
            if (!isSafeIpv6ZoneChar(ch))
            {
                return Unexpected(QCoreApplication::translate(
                    "MinecraftServerTarget", "Invalid IPv6 zone identifier."));
            }
        }
    }

    QHostAddress parsed_ip;
    if (!parsed_ip.setAddress(ip_only.toString()) ||
        parsed_ip.protocol() != QAbstractSocket::IPv6Protocol)
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "Invalid IPv6 server address."));
    }

    quint16 port = k_default_minecraft_port;
    if (!rest.isEmpty())
    {
        if (!rest.startsWith(u':'))
        {
            return Unexpected(QCoreApplication::translate(
                "MinecraftServerTarget",
                "Unexpected characters after ']' in IPv6 server address."));
        }
        const auto port_res = parseStrictPort(rest.sliced(1));
        if (!port_res)
        {
            return Unexpected(port_res.error());
        }
        port = port_res.value();
    }

    return MinecraftServerTarget{ipv6_view.toString(), port};
}
}  // namespace MinecraftServerTargetDetail

MinecraftServerTarget MinecraftServerTarget::parse(QStringView input)
{
    const QStringView full_address = input.trimmed();
    if (full_address.isEmpty() ||
        MinecraftServerTargetDetail::containsWhitespaceOrControl(full_address))
    {
        return MinecraftServerTarget{
            QString(), MinecraftServerTargetDetail::k_default_minecraft_port};
    }

    QStringView address = full_address;
    QStringView port_view;

    // The logic below replicates the exact logic minecraft uses for parsing
    // server addresses. While the conversion is not lossless and eats errors,
    // it ensures the same behavior within Minecraft and PolyMC when entering
    // server addresses.
    bool parsed_bracket = false;
    if (full_address.startsWith(u'['))
    {
        const qsizetype bracket = full_address.indexOf(u']');
        if (bracket > 0)
        {
            parsed_bracket = true;
            const QStringView ipv6 = full_address.sliced(1, bracket - 1);
            const QStringView rest = full_address.sliced(bracket + 1).trimmed();
            address = ipv6;
            if (rest.startsWith(u':') && !ipv6.isEmpty())
            {
                port_view = rest.sliced(1);
            }
        }
    }

    if (!parsed_bracket)
    {
        const qsizetype first_colon = full_address.indexOf(u':');
        if (first_colon >= 0 && full_address.indexOf(u':', first_colon + 1) < 0)
        {
            address = full_address.first(first_colon);
            port_view = full_address.sliced(first_colon + 1);
        }
    }

    quint16 real_port = MinecraftServerTargetDetail::k_default_minecraft_port;
    if (!port_view.isEmpty())
    {
        bool ok = false;
        // toUShort() fails for anything that isn't a valid port, toUInt() would
        // silently wrap it around
        real_port = port_view.toUShort(&ok);

        if (!ok || real_port == 0)
        {
            real_port = MinecraftServerTargetDetail::k_default_minecraft_port;
        }
    }

    return MinecraftServerTarget{address.toString(), real_port};
}

Result<MinecraftServerTarget> MinecraftServerTarget::parseStrict(
    QStringView input)
{
    using namespace MinecraftServerTargetDetail;

    input = input.trimmed();
    if (input.isEmpty())
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "Server address cannot be empty."));
    }
    if (containsWhitespaceOrControl(input))
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget",
            "Server address cannot contain whitespace or control characters."));
    }

    if (input.startsWith(u'['))
    {
        return parseStrictBracketedIpv6(input);
    }

    if (input.contains(u'[') || input.contains(u']'))
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "Unexpected bracket in server address."));
    }

    QStringView host = input;
    quint16 port = k_default_minecraft_port;

    const qsizetype first_colon = input.indexOf(u':');
    if (first_colon >= 0)
    {
        if (input.indexOf(u':', first_colon + 1) >= 0)
        {
            return Unexpected(QCoreApplication::translate(
                "MinecraftServerTarget",
                "IPv6 server addresses must be enclosed in brackets (for "
                "example, [::1] or [::1]:25565)."));
        }
        host = input.first(first_colon);
        if (host.isEmpty())
        {
            return Unexpected(QCoreApplication::translate(
                "MinecraftServerTarget", "Server host cannot be empty."));
        }
        const auto port_res = parseStrictPort(input.sliced(first_colon + 1));
        if (!port_res)
        {
            return Unexpected(port_res.error());
        }
        port = port_res.value();
    }

    if (!isStrictIpv4Address(host) && !isStrictHostname(host))
    {
        return Unexpected(QCoreApplication::translate(
            "MinecraftServerTarget", "Invalid server host \"%1\".")
                              .arg(host.toString()));
    }

    return MinecraftServerTarget{host.toString(), port};
}
