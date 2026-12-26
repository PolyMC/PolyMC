#include "AuthSession.h"
#include <QJsonObject>
#include <QJsonDocument>

using namespace Qt::StringLiterals;

QString AuthSession::serializeUserProperties() const
{
    const QJsonObject user_attributes;
    /*
    for (auto key : u.properties.keys())
    {
        auto array = QJsonArray::fromStringList(u.properties.values(key));
        user_attributes.insert(key, array);
    }
    */
    const QJsonDocument value(user_attributes);
    return QString::fromUtf8(value.toJson(QJsonDocument::Compact));
}

bool AuthSession::MakeOffline(const QString& name)
{
    if (status != PlayableOffline && status != PlayableOnline)
    {
        return false;
    }
    session = u"-"_s;
    player_name = name;
    status = PlayableOffline;
    return true;
}

void AuthSession::MakeDemo()
{
    player_name = u"Player"_s;
    demo = true;
}
