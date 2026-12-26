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

#include <QStringList>

using namespace Qt::StringLiterals;

// FIXME: the way this is written, it can't ever do any sort of validation and
// can accept total junk
MinecraftServerTarget MinecraftServerTarget::parse(const QString& input)
{
    const QString full_address = input.trimmed();
    QStringList split = full_address.split(u":"_s);

    // The logic below replicates the exact logic minecraft uses for parsing
    // server addresses. While the conversion is not lossless and eats errors,
    // it ensures the same behavior within Minecraft and PolyMC when entering
    // server addresses.
    if (full_address.startsWith(u"["_s))
    {
        const int bracket = full_address.indexOf(u"]"_s);
        if (bracket > 0)
        {
            const QString ipv6 = full_address.mid(1, bracket - 1);
            QString port = full_address.mid(bracket + 1).trimmed();

            if (port.startsWith(u":"_s) && !ipv6.isEmpty())
            {
                port = port.mid(1);
                split = QStringList({ipv6, port});
            }
            else
            {
                split = QStringList({ipv6});
            }
        }
    }

    if (split.size() > 2)
    {
        split = QStringList({full_address});
    }

    const QString real_address = split[0];

    quint16 real_port = 25565;
    if (split.size() > 1)
    {
        bool ok = false;
        // toUShort() fails for anything that isn't a valid port, toUInt() would
        // silently wrap it around
        real_port = split[1].toUShort(&ok);

        if (!ok || real_port == 0)
        {
            real_port = 25565;
        }
    }

    return MinecraftServerTarget{real_address, real_port};
}
