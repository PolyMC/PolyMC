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

using namespace Qt::StringLiterals;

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
            return u"Modrinth"_s;
        case Provider::FLAME:
            return u"CurseForge"_s;
    }
    return {};
}
QStringList ProviderCapabilities::hashType(Provider p)
{
    switch (p)
    {
        case Provider::MODRINTH:
            return {u"sha512"_s, u"sha1"_s};
        case Provider::FLAME:
            // Try newer formats first, fall back to old format
            return {u"sha1"_s, u"md5"_s, u"murmur2"_s};
    }
    return {};
}

Result<QString> ProviderCapabilities::hash(Provider provider, QIODevice* device,
                                           QString type)
{
    if (type.isEmpty())
    {
        auto types = hashType(provider);
        if (!types.isEmpty())
        {
            type = types.first();
        }
    }

    QCryptographicHash::Algorithm algo = QCryptographicHash::Sha1;
    switch (provider)
    {
        case Provider::MODRINTH:
        {
            if (type == "sha1"_L1)
            {
                algo = QCryptographicHash::Sha1;
            }
            else if (type == "sha512"_L1)
            {
                algo = QCryptographicHash::Sha512;
            }
            else
            {
                qCWarning(lcModPlatform)
                    << "Unsupported Modrinth hash type:" << type;
                return Unexpected(
                    u"Unsupported Modrinth hash type: %1"_s.arg(type));
            }
            break;
        }
        case Provider::FLAME:
        {
            if (type == "sha1"_L1)
            {
                algo = QCryptographicHash::Sha1;
            }
            else if (type == "md5"_L1)
            {
                algo = QCryptographicHash::Md5;
            }
            else
            {
                qCWarning(lcModPlatform)
                    << "Unsupported CurseForge cryptographic hash type:"
                    << type;
                return Unexpected(
                    u"Unsupported CurseForge cryptographic hash type: %1"_s.arg(
                        type));
            }
            break;
        }
    }

    if (!device || !device->isOpen() || !device->isReadable())
    {
        qCCritical(lcModPlatform) << "Failed to read JAR to create hash!";
        return Unexpected(u"Failed to read file to create hash."_s);
    }

    QCryptographicHash hash(algo);
    std::vector<char> buffer(256 * 1024);
    qint64 length = 0;
    while ((length = device->read(buffer.data(), buffer.size())) > 0)
    {
        hash.addData(QByteArrayView{
            buffer.data(), buffer.data() + static_cast<size_t>(length)});
    }
    if (length < 0)
    {
        qCCritical(lcModPlatform) << "Failed to read JAR to create hash!";
        return Unexpected(u"Failed to read file to create hash: %1"_s.arg(
            device->errorString()));
    }

    Q_ASSERT(hash.result().length() == hash.hashLength(algo));
    return QString::fromLatin1(hash.result().toHex());
}

QString IndexedVersion::displayLabel() const
{
    QString label = version;
    if (!version_number.isEmpty() && !label.contains(version_number))
    {
        label = label.isEmpty()
                    ? version_number
                    : u"%1 (%2)"_s.arg(label, version_number);
    }
    if (label.isEmpty())
    {
        label = fileName;
    }
    if (!mcVersion.isEmpty())
    {
        const QString mc_ver =
            mcVersion.size() == 1
                ? mcVersion.first()
                : u"%1 - %2"_s.arg(mcVersion.first(), mcVersion.last());
        if (!label.contains(mc_ver))
        {
            label = u"%1 [MC %2]"_s.arg(label, mc_ver);
        }
    }
    return label;
}

}  // namespace ModPlatform
