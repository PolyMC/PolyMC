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
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
void tokenToJSONV3(QJsonObject& parent, const Token& t,
                   QLatin1StringView tokenName)
{
    if (!t.persistent)
    {
        return;
    }
    QJsonObject out;
    if (t.issueInstant.isValid())
    {
        out[u"iat"_s] = QJsonValue(t.issueInstant.toSecsSinceEpoch());
    }

    if (t.notAfter.isValid())
    {
        out[u"exp"_s] = QJsonValue(t.notAfter.toSecsSinceEpoch());
    }

    bool save = false;
    if (!t.token.isEmpty())
    {
        out[u"token"_s] = QJsonValue(t.token);
        save = true;
    }
    if (!t.refresh_token.isEmpty())
    {
        out[u"refresh_token"_s] = QJsonValue(t.refresh_token);
        save = true;
    }
    if (t.extra.size())
    {
        out[u"extra"_s] = QJsonObject::fromVariantMap(t.extra);
        save = true;
    }
    if (save)
    {
        parent[tokenName] = out;
    }
}

Token tokenFromJSONV3(const QJsonObject& parent,
                      QLatin1StringView tokenName)
{
    Token out;
    auto tokenObject = parent.value(tokenName).toObject();
    if (tokenObject.isEmpty())
    {
        return out;
    }
    auto issueInstant = tokenObject.value(u"iat"_s);
    if (issueInstant.isDouble())
    {
        out.issueInstant =
            QDateTime::fromSecsSinceEpoch(issueInstant.toInteger());
    }

    auto notAfter = tokenObject.value(u"exp"_s);
    if (notAfter.isDouble())
    {
        out.notAfter = QDateTime::fromSecsSinceEpoch(notAfter.toInteger());
    }

    auto token = tokenObject.value(u"token"_s);
    if (token.isString())
    {
        out.token = token.toString();
        out.validity = Validity::Assumed;
    }

    auto refresh_token = tokenObject.value(u"refresh_token"_s);
    if (refresh_token.isString())
    {
        out.refresh_token = refresh_token.toString();
    }

    auto extra = tokenObject.value(u"extra"_s);
    if (extra.isObject())
    {
        out.extra = extra.toObject().toVariantMap();
    }
    return out;
}

void profileToJSONV3(QJsonObject& parent, const MinecraftProfile& p,
                     QLatin1StringView tokenName)
{
    if (p.id.isEmpty())
    {
        return;
    }
    QJsonObject out;
    out[u"id"_s] = QJsonValue(p.id);
    out[u"name"_s] = QJsonValue(p.name);
    if (!p.currentCape.isEmpty())
    {
        out[u"cape"_s] = p.currentCape;
    }

    {
        QJsonObject skinObj;
        skinObj[u"id"_s] = p.skin.id;
        skinObj[u"url"_s] = p.skin.url;
        skinObj[u"variant"_s] = p.skin.variant;
        if (p.skin.data.size())
        {
            skinObj[u"data"_s] = QString::fromLatin1(p.skin.data.toBase64());
        }
        out[u"skin"_s] = skinObj;
    }

    QJsonArray capesArray;
    for (auto& cape : p.capes)
    {
        QJsonObject capeObj;
        capeObj[u"id"_s] = cape.id;
        capeObj[u"url"_s] = cape.url;
        capeObj[u"alias"_s] = cape.alias;
        if (cape.data.size())
        {
            capeObj[u"data"_s] = QString::fromLatin1(cape.data.toBase64());
        }
        capesArray.push_back(capeObj);
    }
    out[u"capes"_s] = capesArray;
    parent[tokenName] = out;
}

MinecraftProfile profileFromJSONV3(const QJsonObject& parent,
                                   QLatin1StringView tokenName)
{
    MinecraftProfile out;
    auto tokenObject = parent.value(tokenName).toObject();
    if (tokenObject.isEmpty())
    {
        return out;
    }
    {
        auto idV = tokenObject.value(u"id"_s);
        auto nameV = tokenObject.value(u"name"_s);
        if (!idV.isString() || !nameV.isString())
        {
            qCWarning(lcAuth) << "mandatory profile attributes are missing or of "
                          "unexpected type";
            return MinecraftProfile();
        }
        out.name = nameV.toString();
        out.id = idV.toString();
    }

    {
        auto skinV = tokenObject.value(u"skin"_s);
        if (!skinV.isObject())
        {
            qCWarning(lcAuth) << "skin is missing";
            return MinecraftProfile();
        }
        auto skinObj = skinV.toObject();
        auto idV = skinObj.value(u"id"_s);
        auto urlV = skinObj.value(u"url"_s);
        auto variantV = skinObj.value(u"variant"_s);
        if (!idV.isString() || !urlV.isString() || !variantV.isString())
        {
            qCWarning(lcAuth) << "mandatory skin attributes are missing or of "
                          "unexpected type";
            return MinecraftProfile();
        }
        out.skin.id = idV.toString();
        out.skin.url = urlV.toString();
        out.skin.variant = variantV.toString();

        // data for skin is optional
        auto dataV = skinObj.value(u"data"_s);
        if (dataV.isString())
        {
            // TODO: validate base64
            out.skin.data = QByteArray::fromBase64(dataV.toString().toLatin1());
        }
        else if (!dataV.isUndefined())
        {
            qCWarning(lcAuth) << "skin data is something unexpected";
            return MinecraftProfile();
        }
    }

    {
        auto capesV = tokenObject.value(u"capes"_s);
        if (!capesV.isArray())
        {
            qCWarning(lcAuth) << "capes is not an array!";
            return MinecraftProfile();
        }
        auto capesArray = capesV.toArray();
        for (auto capeV : std::as_const(capesArray))
        {
            if (!capeV.isObject())
            {
                qCWarning(lcAuth) << "cape is not an object!";
                return MinecraftProfile();
            }
            auto capeObj = capeV.toObject();
            auto idV = capeObj.value(u"id"_s);
            auto urlV = capeObj.value(u"url"_s);
            auto aliasV = capeObj.value(u"alias"_s);
            if (!idV.isString() || !urlV.isString() || !aliasV.isString())
            {
                qCWarning(lcAuth) << "mandatory skin attributes are missing or of "
                              "unexpected type";
                return MinecraftProfile();
            }
            Cape cape;
            cape.id = idV.toString();
            cape.url = urlV.toString();
            cape.alias = aliasV.toString();

            // data for cape is optional.
            auto dataV = capeObj.value(u"data"_s);
            if (dataV.isString())
            {
                // TODO: validate base64
                cape.data = QByteArray::fromBase64(dataV.toString().toLatin1());
            }
            else if (!dataV.isUndefined())
            {
                qCWarning(lcAuth) << "cape data is something unexpected";
                return MinecraftProfile();
            }
            out.capes[cape.id] = cape;
        }
    }
    // current cape
    {
        auto capeV = tokenObject.value(u"cape"_s);
        if (capeV.isString())
        {
            auto currentCape = capeV.toString();
            if (out.capes.contains(currentCape))
            {
                out.currentCape = currentCape;
            }
        }
    }
    out.validity = Validity::Assumed;
    return out;
}

void entitlementToJSONV3(QJsonObject& parent, MinecraftEntitlement p)
{
    if (p.validity == Validity::None)
    {
        return;
    }
    QJsonObject out;
    out[u"ownsMinecraft"_s] = QJsonValue(p.ownsMinecraft);
    out[u"canPlayMinecraft"_s] = QJsonValue(p.canPlayMinecraft);
    parent[u"entitlement"_s] = out;
}

bool entitlementFromJSONV3(const QJsonObject& parent, MinecraftEntitlement& out)
{
    auto entitlementObject = parent.value(u"entitlement"_s).toObject();
    if (entitlementObject.isEmpty())
    {
        return false;
    }
    {
        auto ownsMinecraftV = entitlementObject.value(u"ownsMinecraft"_s);
        auto canPlayMinecraftV = entitlementObject.value(u"canPlayMinecraft"_s);
        if (!ownsMinecraftV.isBool() || !canPlayMinecraftV.isBool())
        {
            qCWarning(lcAuth)
                << "mandatory attributes are missing or of unexpected type";
            return false;
        }
        out.canPlayMinecraft = canPlayMinecraftV.toBool(false);
        out.ownsMinecraft = ownsMinecraftV.toBool(false);
        out.validity = Validity::Assumed;
    }
    return true;
}

}  // namespace

bool AccountData::resumeStateFromV3(QJsonObject data)
{
    auto typeV = data.value(u"type"_s);
    if (!typeV.isString())
    {
        qCWarning(lcAuth) << "Failed to parse account data: type is missing.";
        return false;
    }
    auto typeS = typeV.toString();
    if (typeS == "MSA"_L1)
    {
        type = AccountType::MSA;
    }
    else if (typeS == "Authlib-Injector"_L1)
    {
        type = AccountType::AuthlibInjector;
    }
    else if (typeS == "Offline"_L1)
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
        auto clientIDV = data.value(u"msa-client-id"_s);
        if (clientIDV.isString())
        {
            msaClientID = clientIDV.toString();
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

void AccountData::setClientToken(QString clientToken)
{
    if (type != AccountType::AuthlibInjector)
    {
        return;
    }
    yggdrasilToken.extra[u"clientToken"_s] = clientToken;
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
