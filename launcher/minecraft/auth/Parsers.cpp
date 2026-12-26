#include "Parsers.h"
#include "Logging.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QMap>
#include <QDebug>
#include <utility>

using namespace Qt::StringLiterals;

namespace Parsers
{

bool getDateTime(QJsonValue value, QDateTime& out)
{
    if (!value.isString())
    {
        return false;
    }
    out = QDateTime::fromString(value.toString(), Qt::ISODate);
    return out.isValid();
}

bool getString(QJsonValue value, QString& out)
{
    if (!value.isString())
    {
        return false;
    }
    out = value.toString();
    return true;
}

bool getNumber(QJsonValue value, double& out)
{
    if (!value.isDouble())
    {
        return false;
    }
    out = value.toDouble();
    return true;
}

bool getNumber(QJsonValue value, int64_t& out)
{
    if (!value.isDouble())
    {
        return false;
    }
    out = value.toInteger();
    return true;
}

bool getBool(QJsonValue value, bool& out)
{
    if (!value.isBool())
    {
        return false;
    }
    out = value.toBool();
    return true;
}

/*
{
   "IssueInstant":"2020-12-07T19:52:08.4463796Z",
   "NotAfter":"2020-12-21T19:52:08.4463796Z",
   "Token":"token",
   "DisplayClaims":{
      "xui":[
         {
            "uhs":"userhash"
         }
      ]
   }
 }
*/
// TODO: handle error responses ...
/*
{
    "Identity":"0",
    "XErr":2148916238,
    "Message":"",
    "Redirect":"https://start.ui.xboxlive.com/AddChildToFamily"
}
// 2148916233 = missing XBox account
// 2148916238 = child account not linked to a family
*/

bool parseXTokenResponse(QByteArray& data, Token& output,
                         QString name)
{
    qCDebug(lcAuth) << "Parsing" << name << ":";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << jsonError.errorString();
        return false;
    }

    auto obj = doc.object();
    if (!getDateTime(obj.value(u"IssueInstant"_s), output.issueInstant))
    {
        qCWarning(lcAuth) << "User IssueInstant is not a timestamp";
        return false;
    }
    if (!getDateTime(obj.value(u"NotAfter"_s), output.notAfter))
    {
        qCWarning(lcAuth) << "User NotAfter is not a timestamp";
        return false;
    }
    if (!getString(obj.value(u"Token"_s), output.token))
    {
        qCWarning(lcAuth) << "User Token is not a string";
        return false;
    }
    auto arrayVal = obj.value(u"DisplayClaims"_s).toObject().value(u"xui"_s);
    if (!arrayVal.isArray())
    {
        qCWarning(lcAuth) << "Missing xui claims array";
        return false;
    }
    bool foundUHS = false;
    for (auto item : arrayVal.toArray())
    {
        if (!item.isObject())
        {
            continue;
        }
        obj = item.toObject();
        if (obj.contains(u"uhs"_s))
        {
            foundUHS = true;
        }
        else
        {
            continue;
        }
        // consume all 'display claims' ... whatever that means
        for (auto iter = obj.begin(); iter != obj.end(); iter++)
        {
            QString claim;
            if (!getString(obj.value(iter.key()), claim))
            {
                qCWarning(lcAuth) << "display claim " << iter.key()
                           << " is not a string...";
                return false;
            }
            output.extra[iter.key()] = claim;
        }

        break;
    }
    if (!foundUHS)
    {
        qCWarning(lcAuth) << "Missing uhs";
        return false;
    }
    output.validity = Validity::Certain;
    qCDebug(lcAuth) << name << "is valid.";
    return true;
}

bool parseMinecraftProfile(QByteArray& data, MinecraftProfile& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << jsonError.errorString();
        return false;
    }

    auto obj = doc.object();
    if (!getString(obj.value(u"id"_s), output.id))
    {
        qCWarning(lcAuth) << "Minecraft profile id is not a string";
        return false;
    }

    if (!getString(obj.value(u"name"_s), output.name))
    {
        qCWarning(lcAuth) << "Minecraft profile name is not a string";
        return false;
    }

    auto skinsArray = obj.value(u"skins"_s).toArray();
    for (auto skin : std::as_const(skinsArray))
    {
        auto skinObj = skin.toObject();
        Skin skinOut;
        if (!getString(skinObj.value(u"id"_s), skinOut.id))
        {
            continue;
        }
        QString state;
        if (!getString(skinObj.value(u"state"_s), state))
        {
            continue;
        }
        if (state != "ACTIVE"_L1)
        {
            continue;
        }
        if (!getString(skinObj.value(u"url"_s), skinOut.url))
        {
            continue;
        }
        if (!getString(skinObj.value(u"variant"_s), skinOut.variant))
        {
            continue;
        }
        // we deal with only the active skin
        output.skin = skinOut;
        break;
    }
    auto capesArray = obj.value(u"capes"_s).toArray();

    QString currentCape;
    for (auto cape : std::as_const(capesArray))
    {
        auto capeObj = cape.toObject();
        Cape capeOut;
        if (!getString(capeObj.value(u"id"_s), capeOut.id))
        {
            continue;
        }
        QString state;
        if (!getString(capeObj.value(u"state"_s), state))
        {
            continue;
        }
        if (state == "ACTIVE"_L1)
        {
            currentCape = capeOut.id;
        }
        if (!getString(capeObj.value(u"url"_s), capeOut.url))
        {
            continue;
        }
        if (!getString(capeObj.value(u"alias"_s), capeOut.alias))
        {
            continue;
        }

        output.capes[capeOut.id] = capeOut;
    }
    output.currentCape = currentCape;
    output.validity = Validity::Certain;
    return true;
}

namespace
{
// these skin URLs are for the MHF_Steve and MHF_Alex accounts (made by a Mojang
// employee) they are needed because the session server doesn't return skin urls
// for default skins
static const QString SKIN_URL_STEVE =
    u"http://textures.minecraft.net/texture/"
    "1a4af718455d4aab528e7a61f86fa25e6a369d1768dcb13f7df319a713eb810b"_s;
static const QString SKIN_URL_ALEX =
    u"http://textures.minecraft.net/texture/"
    "83cee5ca6afcdb171285aa00e8049c297b2dbeba0efb8ff970a5677a1b644032"_s;

bool isDefaultModelSteve(QString uuid)
{
    // need to calculate *Java* hashCode of UUID
    // if number is even, skin/model is steve, otherwise it is alex

    // just in case dashes are in the id
    uuid.remove(u'-');

    if (uuid.size() != 32)
    {
        return true;
    }

    // qulonglong is guaranteed to be 64 bits
    // we need to use unsigned numbers to guarantee truncation below
    qulonglong most = uuid.left(16).toULongLong(nullptr, 16);
    qulonglong least = uuid.right(16).toULongLong(nullptr, 16);
    qulonglong xored = most ^ least;
    return ((static_cast<quint32>(xored >> 32)) ^ static_cast<quint32>(xored)) %
               2 ==
           0;
}
}  // namespace

/**
Uses session server for skin/cape lookup instead of profile,
because locked Mojang accounts cannot access profile endpoint
(https://api.minecraftservices.com/minecraft/profile/)

ref: https://wiki.vg/Mojang_API#UUID_to_Profile_and_Skin.2FCape

{
    "id": "<profile identifier>",
    "name": "<player name>",
    "properties": [
        {
            "name": "textures",
            "value": "<base64 string>"
        }
    ]
}

decoded base64 "value":
{
    "timestamp": <java time in ms>,
    "profileId": "<profile uuid>",
    "profileName": "<player name>",
    "textures": {
        "SKIN": {
            "url": "<player skin URL>"
        },
        "CAPE": {
            "url": "<player cape URL>"
        }
    }
}
*/

bool parseMinecraftProfileMojang(QByteArray& data, MinecraftProfile& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth) << "Failed to parse response as JSON: "
                   << jsonError.errorString();
        return false;
    }

    // Report failure like everything else here, an exception would escape from
    // the network reply's slot
    if (!doc.isObject())
    {
        qCWarning(lcAuth) << "Minecraft profile is not an object";
        return false;
    }
    auto obj = doc.object();
    if (!getString(obj.value(u"id"_s), output.id))
    {
        qCWarning(lcAuth) << "Minecraft profile id is not a string";
        return false;
    }

    if (!getString(obj.value(u"name"_s), output.name))
    {
        qCWarning(lcAuth) << "Minecraft profile name is not a string";
        return false;
    }

    auto propsArray = obj.value(u"properties"_s).toArray();
    QByteArray texturePayload;
    for (auto p : std::as_const(propsArray))
    {
        auto pObj = p.toObject();
        auto name = pObj.value(u"name"_s);
        if (!name.isString() || name.toString() != "textures"_L1)
        {
            continue;
        }

        auto value = pObj.value(u"value"_s);
        if (value.isString())
        {
            texturePayload =
                QByteArray::fromBase64(value.toString().toUtf8(),
                                       QByteArray::AbortOnBase64DecodingErrors);
        }

        if (!texturePayload.isEmpty())
        {
            break;
        }
    }

    if (texturePayload.isNull())
    {
        qCWarning(lcAuth) << "No texture payload data";
        return false;
    }

    doc = QJsonDocument::fromJson(texturePayload, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth) << "Failed to parse response as JSON: "
                   << jsonError.errorString();
        return false;
    }

    if (!doc.isObject())
    {
        qCWarning(lcAuth) << "Session texture payload is not an object";
        return false;
    }
    obj = doc.object();
    auto textures = obj.value(u"textures"_s);
    if (!textures.isObject())
    {
        qCWarning(lcAuth) << "No textures array in response";
        return false;
    }

    Skin skinOut;
    // fill in default skin info ourselves, as this endpoint doesn't provide it
    bool steve = isDefaultModelSteve(output.id);
    skinOut.variant = steve ? u"classic"_s : u"slim"_s;
    skinOut.url = steve ? SKIN_URL_STEVE : SKIN_URL_ALEX;
    // sadly we can't figure this out, but I don't think it really matters...
    skinOut.id = u"00000000-0000-0000-0000-000000000000"_s;
    Cape capeOut;
    auto tObj = textures.toObject();
    for (auto idx = tObj.constBegin(); idx != tObj.constEnd(); ++idx)
    {
        if (idx->isObject())
        {
            if (idx.key() == "SKIN"_L1)
            {
                auto skin = idx->toObject();
                if (!getString(skin.value(u"url"_s), skinOut.url))
                {
                    qCWarning(lcAuth) << "Skin url is not a string";
                    return false;
                }

                auto maybeMeta = skin.find(u"metadata"_s);
                if (maybeMeta != skin.end() && maybeMeta->isObject())
                {
                    auto meta = maybeMeta->toObject();
                    // might not be present
                    getString(meta.value(u"model"_s), skinOut.variant);
                }
            }
            else if (idx.key() == "CAPE"_L1)
            {
                auto cape = idx->toObject();
                if (!getString(cape.value(u"url"_s), capeOut.url))
                {
                    qCWarning(lcAuth) << "Cape url is not a string";
                    return false;
                }

                // we don't know the cape ID as it is not returned from the
                // session server so just fake it - changing capes is probably
                // locked anyway :(
                capeOut.id = u"cape"_s;
                capeOut.alias = u"cape"_s;
            }
        }
    }

    output.skin = skinOut;
    if (capeOut.alias == "cape"_L1)
    {
        output.capes = QMap<QString, Cape>({{capeOut.alias, capeOut}});
        output.currentCape = capeOut.alias;
    }

    output.validity = Validity::Certain;
    return true;
}

bool parseMinecraftEntitlements(QByteArray& data, MinecraftEntitlement& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft entitlements...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << jsonError.errorString();
        return false;
    }

    auto obj = doc.object();
    output.canPlayMinecraft = false;
    output.ownsMinecraft = false;

    auto itemsArray = obj.value(u"items"_s).toArray();
    for (auto item : std::as_const(itemsArray))
    {
        auto itemObj = item.toObject();
        QString name;
        if (!getString(itemObj.value(u"name"_s), name))
        {
            continue;
        }
        if (name == "game_minecraft"_L1)
        {
            output.canPlayMinecraft = true;
        }
        if (name == "product_minecraft"_L1)
        {
            output.ownsMinecraft = true;
        }
    }
    output.validity = Validity::Certain;
    return true;
}

bool parseRolloutResponse(QByteArray& data, bool& result)
{
    qCDebug(lcAuth) << "Parsing Rollout response...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError jsonError;
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth) << "Failed to parse response from "
                      "https://api.minecraftservices.com/rollout/v1/"
                      "msamigration as JSON: "
                   << jsonError.errorString();
        return false;
    }

    auto obj = doc.object();
    QString feature;
    if (!getString(obj.value(u"feature"_s), feature))
    {
        qCWarning(lcAuth) << "Rollout feature is not a string";
        return false;
    }
    if (feature != "msamigration"_L1)
    {
        qCWarning(lcAuth) << "Rollout feature is not what we expected (msamigration), "
                      "but is instead \""
                   << feature << "\"";
        return false;
    }
    if (!getBool(obj.value(u"rollout"_s), result))
    {
        qCWarning(lcAuth) << "Rollout feature is not a string";
        return false;
    }
    return true;
}

bool parseMojangResponse(QByteArray& data, Token& output)
{
    QJsonParseError jsonError;
    qCDebug(lcAuth) << "Parsing Mojang response...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    QJsonDocument doc = QJsonDocument::fromJson(data, &jsonError);
    if (jsonError.error)
    {
        qCWarning(lcAuth) << "Failed to parse response from "
                      "api.minecraftservices.com/launcher/login as JSON: "
                   << jsonError.errorString();
        return false;
    }

    auto obj = doc.object();
    double expires_in = 0;
    if (!getNumber(obj.value(u"expires_in"_s), expires_in))
    {
        qCWarning(lcAuth) << "expires_in is not a valid number";
        return false;
    }
    auto currentTime = QDateTime::currentDateTimeUtc();
    output.issueInstant = currentTime;
    output.notAfter = currentTime.addSecs(expires_in);

    QString username;
    if (!getString(obj.value(u"username"_s), username))
    {
        qCWarning(lcAuth) << "username is not valid";
        return false;
    }

    // TODO: it's a JWT... validate it?
    if (!getString(obj.value(u"access_token"_s), output.token))
    {
        qCWarning(lcAuth) << "access_token is not valid";
        return false;
    }
    output.validity = Validity::Certain;
    qCDebug(lcAuth) << "Mojang response is valid.";
    return true;
}

}  // namespace Parsers
