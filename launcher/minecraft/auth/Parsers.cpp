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

Result<Token> parseXTokenResponse(const QByteArray& data, const QString& name)
{
    qCDebug(lcAuth) << "Parsing" << name << ":";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        return Unexpected(
            u"Failed to parse %1 response as JSON: %2"_s.arg(
                name, json_error.errorString()));
    }
    if (!doc.isObject())
    {
        return Unexpected(u"%1 response is not a JSON object."_s.arg(name));
    }

    Token output;
    const auto obj = doc.object();
    if (!getDateTime(obj.value("IssueInstant"_L1), output.issueInstant))
    {
        return Unexpected(u"%1 IssueInstant is not a timestamp."_s.arg(name));
    }
    if (!getDateTime(obj.value("NotAfter"_L1), output.notAfter))
    {
        return Unexpected(u"%1 NotAfter is not a timestamp."_s.arg(name));
    }
    if (!getString(obj.value("Token"_L1), output.token))
    {
        return Unexpected(u"%1 Token is not a string."_s.arg(name));
    }
    const auto array_value =
        obj.value("DisplayClaims"_L1).toObject().value("xui"_L1);
    if (!array_value.isArray())
    {
        return Unexpected(u"Missing xui claims array in %1 response."_s.arg(name));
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
        if (!claim_object.contains("uhs"_L1))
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
                return Unexpected(u"Display claim %1 in %2 is not a string."_s
                                      .arg(iter.key(), name));
            }
            output.extra[iter.key()] = claim;
        }

        break;
    }
    if (!found_uhs)
    {
        return Unexpected(u"Missing uhs claim in %1 response."_s.arg(name));
    }
    output.validity = Validity::Certain;
    qCDebug(lcAuth) << name << "is valid.";
    return output;
}

Result<MinecraftProfile> parseMinecraftProfile(const QByteArray& data)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        return Unexpected(u"Failed to parse Minecraft profile as JSON: "_s +
                          json_error.errorString());
    }
    if (!doc.isObject())
    {
        return Unexpected(u"Minecraft profile is not a JSON object."_s);
    }

    MinecraftProfile output;
    const auto obj = doc.object();
    if (!getString(obj.value("id"_L1), output.id))
    {
        return Unexpected(u"Minecraft profile id is not a string."_s);
    }

    if (!getString(obj.value("name"_L1), output.name))
    {
        return Unexpected(u"Minecraft profile name is not a string."_s);
    }

    const auto skins_array = obj.value("skins"_L1).toArray();
    for (const auto skin : skins_array)
    {
        const auto skin_object = skin.toObject();
        Skin parsed_skin;
        if (!getString(skin_object.value("id"_L1), parsed_skin.id))
        {
            continue;
        }
        QString state;
        if (!getString(skin_object.value("state"_L1), state))
        {
            continue;
        }
        if (state != "ACTIVE"_L1)
        {
            continue;
        }
        if (!getString(skin_object.value("url"_L1), parsed_skin.url))
        {
            continue;
        }
        if (!getString(skin_object.value("variant"_L1), parsed_skin.variant))
        {
            continue;
        }
        // we deal with only the active skin
        output.skin = parsed_skin;
        break;
    }
    const auto capes_array = obj.value("capes"_L1).toArray();

    QString current_cape;
    for (const auto cape : capes_array)
    {
        const auto cape_object = cape.toObject();
        Cape parsed_cape;
        if (!getString(cape_object.value("id"_L1), parsed_cape.id))
        {
            continue;
        }
        QString state;
        if (!getString(cape_object.value("state"_L1), state))
        {
            continue;
        }
        if (state == "ACTIVE"_L1)
        {
            current_cape = parsed_cape.id;
        }
        if (!getString(cape_object.value("url"_L1), parsed_cape.url))
        {
            continue;
        }
        if (!getString(cape_object.value("alias"_L1), parsed_cape.alias))
        {
            continue;
        }

        output.capes[parsed_cape.id] = parsed_cape;
    }
    output.currentCape = current_cape;
    output.validity = Validity::Certain;
    return output;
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

Result<MinecraftProfile> parseMinecraftProfileMojang(const QByteArray& data)
{
    qCDebug(lcAuth) << "Parsing Minecraft profile...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        return Unexpected(u"Failed to parse response as JSON: "_s +
                          json_error.errorString());
    }

    if (!doc.isObject())
    {
        return Unexpected(u"Minecraft profile is not an object."_s);
    }

    MinecraftProfile output;
    const auto obj = doc.object();
    if (!getString(obj.value("id"_L1), output.id))
    {
        return Unexpected(u"Minecraft profile id is not a string."_s);
    }

    if (!getString(obj.value("name"_L1), output.name))
    {
        return Unexpected(u"Minecraft profile name is not a string."_s);
    }

    const auto properties_array = obj.value("properties"_L1).toArray();
    QByteArray texture_payload;
    for (const auto property : properties_array)
    {
        const auto property_object = property.toObject();
        const auto name = property_object.value("name"_L1);
        if (!name.isString() || name.toString() != "textures"_L1)
        {
            continue;
        }

        const auto value = property_object.value("value"_L1);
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
        return Unexpected(u"No texture payload data in Minecraft profile."_s);
    }

    const QJsonDocument payload_doc =
        QJsonDocument::fromJson(texture_payload, &json_error);
    if (json_error.error)
    {
        return Unexpected(u"Failed to parse texture payload as JSON: "_s +
                          json_error.errorString());
    }

    if (!payload_doc.isObject())
    {
        return Unexpected(u"Session texture payload is not an object."_s);
    }
    const auto payload_object = payload_doc.object();
    const auto textures = payload_object.value("textures"_L1);
    if (!textures.isObject())
    {
        return Unexpected(u"No textures object in session response."_s);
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
                if (!getString(skin.value("url"_L1), parsed_skin.url))
                {
                    return Unexpected(u"Skin url is not a string."_s);
                }

                const auto metadata_it = skin.constFind("metadata"_L1);
                if (metadata_it != skin.constEnd() && metadata_it->isObject())
                {
                    const auto metadata = metadata_it->toObject();
                    // might not be present
                    getString(metadata.value("model"_L1), parsed_skin.variant);
                }
            }
            else if (it.key() == "CAPE"_L1)
            {
                const auto cape = it->toObject();
                if (!getString(cape.value("url"_L1), parsed_cape.url))
                {
                    return Unexpected(u"Cape url is not a string."_s);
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
    return output;
}

Result<MinecraftEntitlement> parseMinecraftEntitlements(const QByteArray& data)
{
    qCDebug(lcAuth) << "Parsing Minecraft entitlements...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif

    QJsonParseError json_error;
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        return Unexpected(
            u"Failed to parse Minecraft entitlements as JSON: "_s +
            json_error.errorString());
    }
    if (!doc.isObject())
    {
        return Unexpected(u"Minecraft entitlements response is not an object."_s);
    }

    MinecraftEntitlement output;
    const auto obj = doc.object();
    output.canPlayMinecraft = false;
    output.ownsMinecraft = false;

    const auto items_array = obj.value("items"_L1).toArray();
    for (const auto item : items_array)
    {
        const auto item_object = item.toObject();
        QString name;
        if (!getString(item_object.value("name"_L1), name))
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
    return output;
}

Result<Token> parseMojangResponse(const QByteArray& data)
{
    QJsonParseError json_error;
    qCDebug(lcAuth) << "Parsing Mojang response...";
#ifndef NDEBUG
    qCDebug(lcAuth) << data;
#endif
    const QJsonDocument doc = QJsonDocument::fromJson(data, &json_error);
    if (json_error.error)
    {
        return Unexpected(
            u"Failed to parse api.minecraftservices.com/launcher/login "
            "response as JSON: "_s +
            json_error.errorString());
    }
    if (!doc.isObject())
    {
        return Unexpected(u"Mojang login response is not a JSON object."_s);
    }

    Token output;
    const auto obj = doc.object();
    double expires_in = 0;
    if (!getNumber(obj.value("expires_in"_L1), expires_in))
    {
        return Unexpected(u"expires_in is not a valid number."_s);
    }
    const auto current_time = QDateTime::currentDateTimeUtc();
    output.issueInstant = current_time;
    output.notAfter = current_time.addSecs(expires_in);

    QString username;
    if (!getString(obj.value("username"_L1), username))
    {
        return Unexpected(u"username is not valid."_s);
    }

    // TODO: it's a JWT... validate it?
    if (!getString(obj.value("access_token"_L1), output.token))
    {
        return Unexpected(u"access_token is not valid."_s);
    }
    output.validity = Validity::Certain;
    qCDebug(lcAuth) << "Mojang response is valid.";
    return output;
}

}  // namespace Parsers
