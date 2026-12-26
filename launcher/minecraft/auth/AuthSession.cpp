#include "AuthSession.h"
#include <QJsonObject>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

QString AuthSession::serializeUserProperties()
{
    QJsonObject userAttrs;
    /*
    for (auto key : u.properties.keys())
    {
        auto array = QJsonArray::fromStringList(u.properties.values(key));
        userAttrs.insert(key, array);
    }
    */
    QJsonDocument value(userAttrs);
    return QString::fromUtf8(value.toJson(QJsonDocument::Compact));
}

bool AuthSession::MakeOffline(QString offline_playername)
{
    if (status != PlayableOffline && status != PlayableOnline)
    {
        return false;
    }
    session = u"-"_s;
    player_name = offline_playername;
    status = PlayableOffline;
    return true;
}

void AuthSession::MakeDemo()
{
    player_name = u"Player"_s;
    demo = true;
}
