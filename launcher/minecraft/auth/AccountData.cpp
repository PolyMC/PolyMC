// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "AccountData.h"
#include "Logging.h"
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonValue>
#include <QDateTime>
#include <QObject>
#include <QDebug>
#include <QUuid>
#include <QRegularExpression>
#include <cstdint>

using namespace Qt::StringLiterals;

namespace
{
void tokenToJSONV3(QJsonObject& parent, const Token& token,
                   QLatin1StringView key)
{
    if (!token.persistent)
    {
        return;
    }
    QJsonObject out;
    if (token.issueInstant.isValid())
    {
        out[u"iat"_s] = QJsonValue(token.issueInstant.toSecsSinceEpoch());
    }

    if (token.notAfter.isValid())
    {
        out[u"exp"_s] = QJsonValue(token.notAfter.toSecsSinceEpoch());
    }

    bool save = false;
    if (!token.token.isEmpty())
    {
        out[u"token"_s] = QJsonValue(token.token);
        save = true;
    }
    if (!token.refresh_token.isEmpty())
    {
        out[u"refresh_token"_s] = QJsonValue(token.refresh_token);
        save = true;
    }
    if (token.extra.size())
    {
        out[u"extra"_s] = QJsonObject::fromVariantMap(token.extra);
        save = true;
    }
    if (save)
    {
        parent[key] = out;
    }
}

Token tokenFromJSONV3(const QJsonObject& parent, QLatin1StringView key)
{
    Token out;
    const auto token_object = parent.value(key).toObject();
    if (token_object.isEmpty())
    {
        return out;
    }
    const auto issue_instant = token_object.value(u"iat"_s);
    if (issue_instant.isDouble())
    {
        out.issueInstant =
            QDateTime::fromSecsSinceEpoch(issue_instant.toInteger());
    }

    const auto not_after = token_object.value(u"exp"_s);
    if (not_after.isDouble())
    {
        out.notAfter = QDateTime::fromSecsSinceEpoch(not_after.toInteger());
    }

    const auto token = token_object.value(u"token"_s);
    if (token.isString())
    {
        out.token = token.toString();
        out.validity = Validity::Assumed;
    }

    const auto refresh_token = token_object.value(u"refresh_token"_s);
    if (refresh_token.isString())
    {
        out.refresh_token = refresh_token.toString();
    }

    const auto extra = token_object.value(u"extra"_s);
    if (extra.isObject())
    {
        out.extra = extra.toObject().toVariantMap();
    }
    return out;
}

void profileToJSONV3(QJsonObject& parent, const MinecraftProfile& profile,
                     QLatin1StringView key)
{
    if (profile.id.isEmpty())
    {
        return;
    }
    QJsonObject out;
    out[u"id"_s] = QJsonValue(profile.id);
    out[u"name"_s] = QJsonValue(profile.name);
    if (!profile.currentCape.isEmpty())
    {
        out[u"cape"_s] = profile.currentCape;
    }

    {
        QJsonObject skin_object;
        skin_object[u"id"_s] = profile.skin.id;
        skin_object[u"url"_s] = profile.skin.url;
        skin_object[u"variant"_s] = profile.skin.variant;
        if (profile.skin.data.size())
        {
            skin_object[u"data"_s] =
                QString::fromLatin1(profile.skin.data.toBase64());
        }
        out[u"skin"_s] = skin_object;
    }

    QJsonArray capes_array;
    for (const auto& cape : profile.capes)
    {
        QJsonObject cape_object;
        cape_object[u"id"_s] = cape.id;
        cape_object[u"url"_s] = cape.url;
        cape_object[u"alias"_s] = cape.alias;
        if (cape.data.size())
        {
            cape_object[u"data"_s] = QString::fromLatin1(cape.data.toBase64());
        }
        capes_array.push_back(cape_object);
    }
    out[u"capes"_s] = capes_array;
    parent[key] = out;
}

MinecraftProfile profileFromJSONV3(const QJsonObject& parent,
                                   QLatin1StringView key)
{
    MinecraftProfile out;
    const auto profile_object = parent.value(key).toObject();
    if (profile_object.isEmpty())
    {
        return out;
    }
    {
        const auto id_value = profile_object.value(u"id"_s);
        const auto name_value = profile_object.value(u"name"_s);
        if (!id_value.isString() || !name_value.isString())
        {
            qCWarning(lcAuth)
                << "mandatory profile attributes are missing or of "
                   "unexpected type";
            return MinecraftProfile();
        }
        out.name = name_value.toString();
        out.id = id_value.toString();
    }

    {
        const auto skin_value = profile_object.value(u"skin"_s);
        if (!skin_value.isObject())
        {
            qCWarning(lcAuth) << "skin is missing";
            return MinecraftProfile();
        }
        const auto skin_object = skin_value.toObject();
        const auto id_value = skin_object.value(u"id"_s);
        const auto url_value = skin_object.value(u"url"_s);
        const auto variant_value = skin_object.value(u"variant"_s);
        if (!id_value.isString() || !url_value.isString() ||
            !variant_value.isString())
        {
            qCWarning(lcAuth)
                << "mandatory skin attributes are missing or of "
                   "unexpected type";
            return MinecraftProfile();
        }
        out.skin.id = id_value.toString();
        out.skin.url = url_value.toString();
        out.skin.variant = variant_value.toString();

        // data for skin is optional
        const auto data_value = skin_object.value(u"data"_s);
        if (data_value.isString())
        {
            // TODO: validate base64
            out.skin.data =
                QByteArray::fromBase64(data_value.toString().toLatin1());
        }
        else if (!data_value.isUndefined())
        {
            qCWarning(lcAuth) << "skin data is something unexpected";
            return MinecraftProfile();
        }
    }

    {
        const auto capes_value = profile_object.value(u"capes"_s);
        if (!capes_value.isArray())
        {
            qCWarning(lcAuth) << "capes is not an array!";
            return MinecraftProfile();
        }
        const auto capes_array = capes_value.toArray();
        for (const auto cape_value : capes_array)
        {
            if (!cape_value.isObject())
            {
                qCWarning(lcAuth) << "cape is not an object!";
                return MinecraftProfile();
            }
            const auto cape_object = cape_value.toObject();
            const auto id_value = cape_object.value(u"id"_s);
            const auto url_value = cape_object.value(u"url"_s);
            const auto alias_value = cape_object.value(u"alias"_s);
            if (!id_value.isString() || !url_value.isString() ||
                !alias_value.isString())
            {
                qCWarning(lcAuth)
                    << "mandatory skin attributes are missing or of "
                       "unexpected type";
                return MinecraftProfile();
            }
            Cape cape;
            cape.id = id_value.toString();
            cape.url = url_value.toString();
            cape.alias = alias_value.toString();

            // data for cape is optional.
            const auto data_value = cape_object.value(u"data"_s);
            if (data_value.isString())
            {
                // TODO: validate base64
                cape.data =
                    QByteArray::fromBase64(data_value.toString().toLatin1());
            }
            else if (!data_value.isUndefined())
            {
                qCWarning(lcAuth) << "cape data is something unexpected";
                return MinecraftProfile();
            }
            out.capes[cape.id] = cape;
        }
    }
    // current cape
    {
        const auto cape_value = profile_object.value(u"cape"_s);
        if (cape_value.isString())
        {
            const auto current_cape = cape_value.toString();
            if (out.capes.contains(current_cape))
            {
                out.currentCape = current_cape;
            }
        }
    }
    out.validity = Validity::Assumed;
    return out;
}

void entitlementToJSONV3(QJsonObject& parent,
                         const MinecraftEntitlement& entitlement)
{
    if (entitlement.validity == Validity::None)
    {
        return;
    }
    QJsonObject out;
    out[u"ownsMinecraft"_s] = QJsonValue(entitlement.ownsMinecraft);
    out[u"canPlayMinecraft"_s] = QJsonValue(entitlement.canPlayMinecraft);
    parent[u"entitlement"_s] = out;
}

bool entitlementFromJSONV3(const QJsonObject& parent, MinecraftEntitlement& out)
{
    const auto entitlement_object = parent.value(u"entitlement"_s).toObject();
    if (entitlement_object.isEmpty())
    {
        return false;
    }
    const auto owns_minecraft_value =
        entitlement_object.value(u"ownsMinecraft"_s);
    const auto can_play_minecraft_value =
        entitlement_object.value(u"canPlayMinecraft"_s);
    if (!owns_minecraft_value.isBool() || !can_play_minecraft_value.isBool())
    {
        qCWarning(lcAuth)
            << "mandatory attributes are missing or of unexpected type";
        return false;
    }
    out.canPlayMinecraft = can_play_minecraft_value.toBool(false);
    out.ownsMinecraft = owns_minecraft_value.toBool(false);
    out.validity = Validity::Assumed;
    return true;
}

}  // namespace

bool AccountData::resumeStateFromV3(const QJsonObject& data)
{
    const auto type_value = data.value(u"type"_s);
    if (!type_value.isString())
    {
        qCWarning(lcAuth) << "Failed to parse account data: type is missing.";
        return false;
    }
    const QString type_string = type_value.toString();
    if (type_string == "MSA"_L1)
    {
        type = AccountType::MSA;
    }
    else if (type_string == "Authlib-Injector"_L1)
    {
        type = AccountType::AuthlibInjector;
    }
    else if (type_string == "Offline"_L1)
    {
        type = AccountType::Offline;
    }
    else
    {
        qCWarning(lcAuth) << "Failed to parse account data: type is not recognized.";
        return false;
    }

    if (type == AccountType::AuthlibInjector)
    {
        authlibInjectorBaseUrl = data.value(u"authlibInjectorUrl"_s).toString();
    }

    if (type == AccountType::MSA)
    {
        const auto client_id_value = data.value(u"msa-client-id"_s);
        if (client_id_value.isString())
        {
            msaClientID = client_id_value.toString();
        }  // leave msaClientID empty if it doesn't exist or isn't a string
        msaToken = tokenFromJSONV3(data, "msa"_L1);
        userToken = tokenFromJSONV3(data, "utoken"_L1);
        xboxApiToken = tokenFromJSONV3(data, "xrp-main"_L1);
        mojangservicesToken = tokenFromJSONV3(data, "xrp-mc"_L1);
    }

    yggdrasilToken = tokenFromJSONV3(data, "ygg"_L1);
    minecraftProfile = profileFromJSONV3(data, "profile"_L1);
    if (!entitlementFromJSONV3(data, minecraftEntitlement))
    {
        if (minecraftProfile.validity != Validity::None)
        {
            minecraftEntitlement.canPlayMinecraft = true;
            minecraftEntitlement.ownsMinecraft = true;
            minecraftEntitlement.validity = Validity::Assumed;
        }
    }

    validity_ = minecraftProfile.validity;
    return true;
}

QJsonObject AccountData::saveState() const
{
    QJsonObject output;
    if (type == AccountType::MSA)
    {
        output[u"type"_s] = u"MSA"_s;
        output[u"msa-client-id"_s] = msaClientID;
        tokenToJSONV3(output, msaToken, "msa"_L1);
        tokenToJSONV3(output, userToken, "utoken"_L1);
        tokenToJSONV3(output, xboxApiToken, "xrp-main"_L1);
        tokenToJSONV3(output, mojangservicesToken, "xrp-mc"_L1);
    }
    else if (type == AccountType::AuthlibInjector)
    {
        output[u"type"_s] = u"Authlib-Injector"_s;
        output[u"authlibInjectorUrl"_s] = authlibInjectorBaseUrl;
    }
    else if (type == AccountType::Offline)
    {
        output[u"type"_s] = u"Offline"_s;
    }

    tokenToJSONV3(output, yggdrasilToken, "ygg"_L1);
    profileToJSONV3(output, minecraftProfile, "profile"_L1);
    entitlementToJSONV3(output, minecraftEntitlement);
    return output;
}

QString AccountData::userName() const
{
    if (type == AccountType::MSA)
    {
        return QString();
    }
    return yggdrasilToken.extra[u"userName"_s].toString();
}

QString AccountData::accessToken() const
{
    return yggdrasilToken.token;
}

QString AccountData::clientToken() const
{
    if (type != AccountType::AuthlibInjector)
    {
        return QString();
    }
    return yggdrasilToken.extra[u"clientToken"_s].toString();
}

void AccountData::setClientToken(const QString& token)
{
    if (type != AccountType::AuthlibInjector)
    {
        return;
    }
    yggdrasilToken.extra[u"clientToken"_s] = token;
}

void AccountData::generateClientTokenIfMissing()
{
    if (yggdrasilToken.extra.contains(u"clientToken"_s))
    {
        return;
    }
    invalidateClientToken();
}

void AccountData::invalidateClientToken()
{
    if (type != AccountType::AuthlibInjector)
    {
        return;
    }
    yggdrasilToken.extra[u"clientToken"_s] =
        QUuid::createUuid().toString(QUuid::Id128);
}

QString AccountData::profileId() const
{
    return minecraftProfile.id;
}

QString AccountData::profileName() const
{
    if (minecraftProfile.name.size() == 0)
    {
        return QObject::tr("No profile (%1)").arg(accountDisplayString());
    }
    else
    {
        return minecraftProfile.name;
    }
}

QString AccountData::accountDisplayString() const
{
    switch (type)
    {
        case AccountType::AuthlibInjector:
        {
            return userName();
        }
        case AccountType::Offline:
        {
            return QObject::tr("<Offline>");
        }
        case AccountType::MSA:
        {
            if (xboxApiToken.extra.contains(u"gtg"_s))
            {
                return xboxApiToken.extra[u"gtg"_s].toString();
            }
            return u"Xbox profile missing"_s;
        }
        default:
        {
            return u"Invalid Account"_s;
        }
    }
}

QString AccountData::lastError() const
{
    return errorString;
}
