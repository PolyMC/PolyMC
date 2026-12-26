#include "Parsers.h"
#include "Logging.h"

#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonParseError>
#include <QMap>
#include <QDebug>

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

bool parseXTokenResponse(const QByteArray& data, Token& output,
                         const QString& name)
{
    qCDebug(lcAuth) << "Parsing" << name << ":";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << json_error.errorString();
        return false;
    }

    const auto obj = doc.object();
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
    const auto array_value =
        obj.value(u"DisplayClaims"_s).toObject().value(u"xui"_s);
    if (!array_value.isArray())
    {
        qCWarning(lcAuth) << "Missing xui claims array";
        return false;
    }
    bool found_uhs = false;
    const auto xui_array = array_value.toArray();
    for (const auto item : xui_array)
    {
        if (!item.isObject())
        {
            continue;
        }
        const auto claim_object = item.toObject();
        if (!claim_object.contains(u"uhs"_s))
        {
            continue;
        }
        found_uhs = true;
        // consume all 'display claims' ... whatever that means
        for (auto iter = claim_object.constBegin();
             iter != claim_object.constEnd(); ++iter)
        {
            QString claim;
            if (!getString(iter.value(), claim))
            {
                qCWarning(lcAuth) << "display claim " << iter.key()
                                  << " is not a string...";
                return false;
            }
            output.extra[iter.key()] = claim;
        }

        break;
    }
    if (!found_uhs)
    {
        qCWarning(lcAuth) << "Missing uhs";
        return false;
    }
    output.validity = Validity::Certain;
    qCDebug(lcAuth) << name << "is valid.";
    return true;
}

bool parseMinecraftProfile(const QByteArray& data, MinecraftProfile& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << json_error.errorString();
        return false;
    }

    const auto obj = doc.object();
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

    const auto skins_array = obj.value(u"skins"_s).toArray();
    for (const auto skin : skins_array)
    {
        const auto skin_object = skin.toObject();
        Skin parsed_skin;
        if (!getString(skin_object.value(u"id"_s), parsed_skin.id))
        {
            continue;
        }
        QString state;
        if (!getString(skin_object.value(u"state"_s), state))
        {
            continue;
        }
        if (state != "ACTIVE"_L1)
        {
            continue;
        }
        if (!getString(skin_object.value(u"url"_s), parsed_skin.url))
        {
            continue;
        }
        if (!getString(skin_object.value(u"variant"_s), parsed_skin.variant))
        {
            continue;
        }
        // we deal with only the active skin
        output.skin = parsed_skin;
        break;
    }
    const auto capes_array = obj.value(u"capes"_s).toArray();

    QString current_cape;
    for (const auto cape : capes_array)
    {
        const auto cape_object = cape.toObject();
        Cape parsed_cape;
        if (!getString(cape_object.value(u"id"_s), parsed_cape.id))
        {
            continue;
        }
        QString state;
        if (!getString(cape_object.value(u"state"_s), state))
        {
            continue;
        }
        if (state == "ACTIVE"_L1)
        {
            current_cape = parsed_cape.id;
        }
        if (!getString(cape_object.value(u"url"_s), parsed_cape.url))
        {
            continue;
        }
        if (!getString(cape_object.value(u"alias"_s), parsed_cape.alias))
        {
            continue;
        }

        output.capes[parsed_cape.id] = parsed_cape;
    }
    output.currentCape = current_cape;
    output.validity = Validity::Certain;
    return true;
}

namespace
{
// these skin URLs are for the MHF_Steve and MHF_Alex accounts (made by a Mojang
// employee) they are needed because the session server doesn't return skin urls
// for default skins
const QString g_skin_url_steve =
    u"http://textures.minecraft.net/texture/"
    "1a4af718455d4aab528e7a61f86fa25e6a369d1768dcb13f7df319a713eb810b"_s;
const QString g_skin_url_alex =
    u"http://textures.minecraft.net/texture/"
    "83cee5ca6afcdb171285aa00e8049c297b2dbeba0efb8ff970a5677a1b644032"_s;

bool isDefaultModelSteve(QStringView rawuuid)
{
    // need to calculate *Java* hashCode of UUID
    // if number is even, skin/model is steve, otherwise it is alex

    QString stripped;
    QStringView uuid = rawuuid;
    if (uuid.contains(u'-'))
    {
        stripped = uuid.toString();
        stripped.remove(u'-');
        uuid = stripped;
    }

    if (uuid.size() != 32)
    {
        return true;
    }

    // qulonglong is guaranteed to be 64 bits
    // we need to use unsigned numbers to guarantee truncation below
    const qulonglong most = uuid.first(16).toULongLong(nullptr, 16);
    const qulonglong least = uuid.last(16).toULongLong(nullptr, 16);
    const qulonglong xored = most ^ least;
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

bool parseMinecraftProfileMojang(const QByteArray& data,
                                 MinecraftProfile& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth) << "Failed to parse response as JSON: "
                          << json_error.errorString();
        return false;
    }

    // Report failure like everything else here, an exception would escape from
    // the network reply's slot
    if (!doc.isObject())
    {
        qCWarning(lcAuth) << "Minecraft profile is not an object";
        return false;
    }
    const auto obj = doc.object();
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

    const auto properties_array = obj.value(u"properties"_s).toArray();
    QByteArray texture_payload;
    for (const auto property : properties_array)
    {
        const auto property_object = property.toObject();
        const auto name = property_object.value(u"name"_s);
        if (!name.isString() || name.toString() != "textures"_L1)
        {
            continue;
        }

        const auto value = property_object.value(u"value"_s);
        if (value.isString())
        {
            texture_payload =
                QByteArray::fromBase64(value.toString().toUtf8(),
                                       QByteArray::AbortOnBase64DecodingErrors);
        }

        if (!texture_payload.isEmpty())
        {
            break;
        }
    }

    if (texture_payload.isNull())
    {
        qCWarning(lcAuth) << "No texture payload data";
        return false;
    }

    const QJsonDocument payload_doc =
        QJsonDocument::fromJson(texture_payload, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth) << "Failed to parse response as JSON: "
                          << json_error.errorString();
        return false;
    }

    if (!payload_doc.isObject())
    {
        qCWarning(lcAuth) << "Session texture payload is not an object";
        return false;
    }
    const auto payload_object = payload_doc.object();
    const auto textures = payload_object.value(u"textures"_s);
    if (!textures.isObject())
    {
        qCWarning(lcAuth) << "No textures array in response";
        return false;
    }

    Skin parsed_skin;
    // fill in default skin info ourselves, as this endpoint doesn't provide it
    const bool is_steve = isDefaultModelSteve(output.id);
    parsed_skin.variant = is_steve ? u"classic"_s : u"slim"_s;
    parsed_skin.url = is_steve ? g_skin_url_steve : g_skin_url_alex;
    // sadly we can't figure this out, but I don't think it really matters...
    parsed_skin.id = u"00000000-0000-0000-0000-000000000000"_s;
    Cape parsed_cape;
    const auto textures_object = textures.toObject();
    for (auto it = textures_object.constBegin();
         it != textures_object.constEnd(); ++it)
    {
        if (it->isObject())
        {
            if (it.key() == "SKIN"_L1)
            {
                const auto skin = it->toObject();
                if (!getString(skin.value(u"url"_s), parsed_skin.url))
                {
                    qCWarning(lcAuth) << "Skin url is not a string";
                    return false;
                }

                const auto metadata_it = skin.constFind(u"metadata"_s);
                if (metadata_it != skin.constEnd() && metadata_it->isObject())
                {
                    const auto metadata = metadata_it->toObject();
                    // might not be present
                    getString(metadata.value(u"model"_s), parsed_skin.variant);
                }
            }
            else if (it.key() == "CAPE"_L1)
            {
                const auto cape = it->toObject();
                if (!getString(cape.value(u"url"_s), parsed_cape.url))
                {
                    qCWarning(lcAuth) << "Cape url is not a string";
                    return false;
                }

                // we don't know the cape ID as it is not returned from the
                // session server so just fake it - changing capes is probably
                // locked anyway :(
                parsed_cape.id = u"cape"_s;
                parsed_cape.alias = u"cape"_s;
            }
        }
    }

    output.skin = parsed_skin;
    if (parsed_cape.alias == "cape"_L1)
    {
        output.capes = QMap<QString, Cape>({{parsed_cape.alias, parsed_cape}});
        output.currentCape = parsed_cape.alias;
    }

    output.validity = Validity::Certain;
    return true;
}

bool parseMinecraftEntitlements(const QByteArray& data,
                                MinecraftEntitlement& output)
{
    qCDebug(lcAuth) << "Parsing Minecraft entitlements...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth)
            << "Failed to parse response from user.auth.xboxlive.com as JSON: "
            << json_error.errorString();
        return false;
    }

    const auto obj = doc.object();
    output.canPlayMinecraft = false;
    output.ownsMinecraft = false;

    const auto items_array = obj.value(u"items"_s).toArray();
    for (const auto item : items_array)
    {
        const auto item_object = item.toObject();
        QString name;
        if (!getString(item_object.value(u"name"_s), name))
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

bool parseRolloutResponse(const QByteArray& data, bool& result)
{
    qCDebug(lcAuth) << "Parsing Rollout response...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth) << "Failed to parse response from "
                             "https://api.minecraftservices.com/rollout/v1/"
                             "msamigration as JSON: "
                          << json_error.errorString();
        return false;
    }

    const auto obj = doc.object();
    QString feature;
    if (!getString(obj.value(u"feature"_s), feature))
    {
        qCWarning(lcAuth) << "Rollout feature is not a string";
        return false;
    }
    if (feature != "msamigration"_L1)
    {
        qCWarning(lcAuth)
            << "Rollout feature is not what we expected (msamigration), "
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

bool parseMojangResponse(const QByteArray& data, Token& output)
{
    QJsonParseError json_error;
    qCDebug(lcAuth) << "Parsing Mojang response...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        qCWarning(lcAuth) << "Failed to parse response from "
                             "api.minecraftservices.com/launcher/login as JSON: "
                          << json_error.errorString();
        return false;
    }

    const auto obj = doc.object();
    double expires_in = 0;
    if (!getNumber(obj.value(u"expires_in"_s), expires_in))
    {
        qCWarning(lcAuth) << "expires_in is not a valid number";
        return false;
    }
    const auto current_time = QDateTime::currentDateTimeUtc();
    output.issueInstant = current_time;
    output.notAfter = current_time.addSecs(expires_in);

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
