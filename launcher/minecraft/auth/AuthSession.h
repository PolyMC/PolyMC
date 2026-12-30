#pragma once

#include <QString>
#include <memory>

class MinecraftAccount;
class QNetworkAccessManager;

struct AuthSession
{
    bool MakeOffline(const QString& name);
    void MakeDemo();

    QString serializeUserProperties() const;

    enum Status
    {
        Undetermined,
        RequiresProfileSetup,
        PlayableOffline,
        PlayableOnline
    } status = Undetermined;

    // client token
    QString client_token;
    // account user name
    QString username;
    // combined session ID
    QString session;
    // volatile auth token
    QString access_token;
    // profile name
    QString player_name;
    // profile ID
    QString uuid;
    // account type
    QString user_type;

    // If not using authlib injector, this is blank.
    QString authlib_injector_base_url;

    // Did the user request online mode?
    bool wants_online = true;

    // Is this a demo session?
    bool demo = false;
};

using AuthSessionPtr = std::shared_ptr<AuthSession>;
