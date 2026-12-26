// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "modplatform/ModIndex.h"
#include "Logging.h"

#include <QByteArrayView>
#include <QCryptographicHash>
#include <QDebug>
#include <QIODevice>

#include <vector>

namespace ModPlatform
{

const char* ProviderCapabilities::name(Provider p)
{
    switch (p)
    {
        case Provider::MODRINTH:
            return "modrinth";
        case Provider::FLAME:
            return "curseforge";
    }
    return {};
}
QString ProviderCapabilities::readableName(Provider p)
{
    switch (p)
    {
        case Provider::MODRINTH:
            return "Modrinth";
        case Provider::FLAME:
            return "CurseForge";
    }
    return {};
}
QStringList ProviderCapabilities::hashType(Provider p)
{
    switch (p)
    {
        case Provider::MODRINTH:
            return {"sha512", "sha1"};
        case Provider::FLAME:
            // Try newer formats first, fall back to old format
            return {"sha1", "md5", "murmur2"};
    }
    return {};
}

QString ProviderCapabilities::hash(Provider p, QIODevice* device, QString type)
{
    if (type.isEmpty())
    {
        auto types = hashType(p);
        if (!types.isEmpty())
        {
            type = types.first();
        }
    }

    QCryptographicHash::Algorithm algo = QCryptographicHash::Sha1;
    switch (p)
    {
        case Provider::MODRINTH:
        {
            if (type == "sha1")
            {
                algo = QCryptographicHash::Sha1;
            }
            else if (type == "sha512")
            {
                algo = QCryptographicHash::Sha512;
            }
            else
            {
                qCWarning(lcModPlatform) << "Unsupported Modrinth hash type:" << type;
                return {};
            }
            break;
        }
        case Provider::FLAME:
        {
            if (type == "sha1")
            {
                algo = QCryptographicHash::Sha1;
            }
            else if (type == "md5")
            {
                algo = QCryptographicHash::Md5;
            }
            else
            {
                qCWarning(lcModPlatform) << "Unsupported CurseForge cryptographic hash type:"
                           << type;
                return {};
            }
            break;
        }
    }

    if (!device || !device->isOpen() || !device->isReadable())
    {
        qCCritical(lcModPlatform) << "Failed to read JAR to create hash!";
        return {};
    }

    QCryptographicHash hash(algo);
    std::vector<char> buffer(256 * 1024);
    qint64 length = 0;
    while ((length = device->read(buffer.data(), buffer.size())) > 0)
    {
        hash.addData(QByteArrayView{buffer.data(), qsizetype(length)});
    }
    if (length < 0)
    {
        qCCritical(lcModPlatform) << "Failed to read JAR to create hash!";
        return {};
    }

    Q_ASSERT(hash.result().length() == hash.hashLength(algo));
    return {hash.result().toHex()};
}

}  // namespace ModPlatform
