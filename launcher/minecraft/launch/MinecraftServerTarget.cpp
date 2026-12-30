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

namespace
{
bool hasUnsafeAddressChars(QStringView value)
{
    for (const QChar ch : value)
    {
        if (ch.unicode() < 0x20 || ch.isSpace())
        {
            return true;
        }
    }
    return false;
}
}  // namespace

MinecraftServerTarget MinecraftServerTarget::parse(QStringView input)
{
    const QStringView full_address = input.trimmed();
    if (full_address.isEmpty() || hasUnsafeAddressChars(full_address))
    {
        return MinecraftServerTarget{QString(), 25565};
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

    quint16 real_port = 25565;
    if (!port_view.isEmpty())
    {
        bool ok = false;
        // toUShort() fails for anything that isn't a valid port, toUInt() would
        // silently wrap it around
        real_port = port_view.toUShort(&ok);

        if (!ok || real_port == 0)
        {
            real_port = 25565;
        }
    }

    return MinecraftServerTarget{address.toString(), real_port};
}
