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
 *      Authors: Orochimarufan <orochimarufan.x3@gmail.com>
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

#include "MinecraftAccount.h"
#include "Logging.h"

#include <QUuid>
#include <QJsonObject>
#include <QRegularExpression>
#include <QByteArray>
#include <QCryptographicHash>
#include <QDateTime>

#include <QDebug>

#include <QPainter>

#include "flows/MSA.h"
#include "flows/AuthlibInjector.h"
#include "flows/Offline.h"
#include "minecraft/auth/AccountData.h"
#include "minecraft/auth/AccountTask.h"
#include "tasks/Task.h"

using namespace Qt::StringLiterals;

// Basically the same as
// https://github.com/qt/qtbase/blob/5.12/src/corelib/plugin/quuid.cpp#L152C1-L173C2,
// but unfortunately they don't allow us to specify a byte array for the
// namespace, we only get to specify a fixed length Uuid so I have to copy it
// and modify it ever so slightly.
static QUuid createUuidFromName(const QByteArray& ns, const QByteArray& name,
                                QCryptographicHash::Algorithm algorithm,
                                int version)
{
    QByteArray hash_result;

    // create a scope so later resize won't reallocate
    {
        QCryptographicHash hash(algorithm);
        hash.addData(ns);
        hash.addData(name);
        hash_result = hash.result();
    }
    hash_result.resize(16);  // Sha1 will be too long

    QUuid result = QUuid::fromRfc4122(hash_result);

    result.data3 &= 0x0FFF;
    result.data3 |= (version << 12);
    result.data4[0] &= 0x3F;
    result.data4[0] |= 0x80;

    return result;
}

static QUuid createUuidV3(const QByteArray& ns, const QByteArray& name)
{
    return createUuidFromName(ns, name, QCryptographicHash::Md5, 3);
}

MinecraftAccount::MinecraftAccount(QObject* parent)
    : QObject(parent), data(std::make_shared<AccountData>())
{
    data->internalId = QUuid::createUuid().toString(QUuid::Id128);
}

MinecraftAccount::~MinecraftAccount() = default;

MinecraftAccountPtr MinecraftAccount::loadFromJsonV3(const QJsonObject& json)
{
    auto account = makeSharedQObject<MinecraftAccount>();
    if (account->data->resumeStateFromV3(json))
    {
        return account;
    }
    return nullptr;
}

MinecraftAccountPtr MinecraftAccount::createAuthlibInjectorFromUsername(
    const QString& username, const QString& url)
{
    auto account = makeSharedQObject<MinecraftAccount>();
    account->data->type = AccountType::AuthlibInjector;
    account->data->authlibInjectorBaseUrl = url;
    account->data->yggdrasilToken.extra[u"userName"_s] = username;
    account->data->yggdrasilToken.extra[u"clientToken"_s] =
        QUuid::createUuid().toString(QUuid::Id128);
    account->data->minecraftEntitlement.ownsMinecraft = true;
    account->data->minecraftEntitlement.canPlayMinecraft = true;
    return account;
}

MinecraftAccountPtr MinecraftAccount::createBlankMSA()
{
    auto account = makeSharedQObject<MinecraftAccount>();
    account->data->type = AccountType::MSA;
    return account;
}

MinecraftAccountPtr MinecraftAccount::createOffline(const QString& username)
{
    auto account = makeSharedQObject<MinecraftAccount>();
    account->data->type = AccountType::Offline;
    account->data->yggdrasilToken.token = u"offline"_s;
    account->data->yggdrasilToken.validity = Validity::Certain;
    account->data->yggdrasilToken.issueInstant =
        QDateTime::currentDateTimeUtc();
    account->data->yggdrasilToken.extra[u"userName"_s] = username;
    account->data->yggdrasilToken.extra[u"clientToken"_s] =
        QUuid::createUuid().toString(QUuid::Id128);
    account->data->minecraftEntitlement.ownsMinecraft = true;
    account->data->minecraftEntitlement.canPlayMinecraft = true;
    account->data->minecraftProfile.id =
        createUuidV3("OfflinePlayer:", username.toUtf8())
            .toString(QUuid::Id128);
    account->data->minecraftProfile.name = username;
    account->data->minecraftProfile.validity = Validity::Certain;
    return account;
}

QJsonObject MinecraftAccount::saveToJson() const
{
    return data->saveState();
}

AccountState MinecraftAccount::accountState() const
{
    return data->accountState;
}

QPixmap MinecraftAccount::getFace() const
{
    QPixmap skin_texture;
    if (!skin_texture.loadFromData(data->minecraftProfile.skin.data, "PNG"))
    {
        return QPixmap();
    }
    QPixmap skin(8, 8);
    skin.fill(Qt::transparent);
    {
        QPainter painter(&skin);
        painter.drawPixmap(0, 0, skin_texture, 8, 8, 8, 8);
        painter.drawPixmap(0, 0, skin_texture, 40, 8, 8, 8);
    }
    return skin.scaled(64, 64, Qt::KeepAspectRatio);
}

AccountTask* MinecraftAccount::login(const QString& password)
{
    Q_ASSERT(m_currentTask.get() == nullptr);

    if (data->type == AccountType::AuthlibInjector)
    {
        m_currentTask.reset(new AuthlibInjectorLogin(data, password));
    }
    if (!m_currentTask)
    {
        return nullptr;
    }
    connect(m_currentTask.get(), &Task::succeeded, this,
            &MinecraftAccount::authSucceeded);
    connect(m_currentTask.get(), &Task::failed, this,
            &MinecraftAccount::authFailed);
    connect(m_currentTask.get(), &Task::aborted, this,
            &MinecraftAccount::authAborted);
    Q_EMIT activityChanged(true);
    return m_currentTask.get();
}

AccountTask* MinecraftAccount::loginMSA()
{
    Q_ASSERT(m_currentTask.get() == nullptr);

    m_currentTask.reset(new MSAInteractive(data));
    connect(m_currentTask.get(), &Task::succeeded, this,
            &MinecraftAccount::authSucceeded);
    connect(m_currentTask.get(), &Task::failed, this,
            &MinecraftAccount::authFailed);
    connect(m_currentTask.get(), &Task::aborted, this,
            &MinecraftAccount::authAborted);
    Q_EMIT activityChanged(true);
    return m_currentTask.get();
}

AccountTask* MinecraftAccount::loginOffline()
{
    Q_ASSERT(m_currentTask.get() == nullptr);

    m_currentTask.reset(new OfflineLogin(data));
    connect(m_currentTask.get(), &Task::succeeded, this,
            &MinecraftAccount::authSucceeded);
    connect(m_currentTask.get(), &Task::failed, this,
            &MinecraftAccount::authFailed);
    connect(m_currentTask.get(), &Task::aborted, this,
            &MinecraftAccount::authAborted);
    Q_EMIT activityChanged(true);
    return m_currentTask.get();
}

AccountTask* MinecraftAccount::refresh()
{
    if (m_currentTask)
    {
        return m_currentTask.get();
    }

    switch (data->type)
    {
        case AccountType::MSA:
            m_currentTask.reset(new MSASilent(data));
            break;
        case AccountType::Offline:
            m_currentTask.reset(new OfflineRefresh(data));
            break;
        case AccountType::AuthlibInjector:
            m_currentTask.reset(new AuthlibInjectorRefresh(data));
            break;
    }

    connect(m_currentTask.get(), &Task::succeeded, this,
            &MinecraftAccount::authSucceeded);
    connect(m_currentTask.get(), &Task::failed, this,
            &MinecraftAccount::authFailed);
    connect(m_currentTask.get(), &Task::aborted, this,
            &MinecraftAccount::authAborted);
    Q_EMIT activityChanged(true);
    return m_currentTask.get();
}

AccountTask* MinecraftAccount::currentTask() const
{
    return m_currentTask.get();
}

void MinecraftAccount::authSucceeded()
{
    m_currentTask.reset();
    Q_EMIT changed();
    Q_EMIT activityChanged(false);
}

void MinecraftAccount::authAborted()
{
    if (data->accountState == AccountState::Working)
    {
        data->accountState = AccountState::Unchecked;
    }
    authFailed(tr("Aborted"));
}

void MinecraftAccount::authFailed(QString /*reason*/)
{
    switch (m_currentTask->taskState())
    {
        case AccountTaskState::STATE_OFFLINE:
        case AccountTaskState::STATE_DISABLED:
        {
            // NOTE: user will need to fix this themselves.
        }
        case AccountTaskState::STATE_FAILED_SOFT:
        {
            // NOTE: this doesn't do much. There was an error of some sort.
        }
        break;
        case AccountTaskState::STATE_FAILED_HARD:
        {
            if (isMSA())
            {
                data->msaToken.token = QString();
                data->msaToken.refresh_token = QString();
                data->msaToken.validity = Validity::None;
                data->validity_ = Validity::None;
            }
            else
            {
                data->yggdrasilToken.token = QString();
                data->yggdrasilToken.validity = Validity::None;
                data->validity_ = Validity::None;
            }
            Q_EMIT changed();
        }
        break;
        case AccountTaskState::STATE_FAILED_GONE:
        {
            data->validity_ = Validity::None;
            Q_EMIT changed();
        }
        break;
        case AccountTaskState::STATE_CREATED:
        case AccountTaskState::STATE_WORKING:
        case AccountTaskState::STATE_SUCCEEDED:
        {
            // Not reachable here, as they are not failures.
        }
    }
    m_currentTask.reset();
    Q_EMIT activityChanged(false);
}

bool MinecraftAccount::isActive() const
{
    return m_currentTask != nullptr;
}

bool MinecraftAccount::shouldRefresh() const
{
    /*
     * Never refresh accounts that are being used by the game, it breaks the
     * game session. Always refresh accounts that have not been refreshed yet
     * during this session. Don't refresh broken accounts. Refresh accounts that
     * would expire in the next 12 hours (fresh token validity is 24 hours).
     */
    if (isInUse())
    {
        return false;
    }
    switch (data->validity_)
    {
        case Validity::Certain:
        {
            break;
        }
        case Validity::None:
        {
            return false;
        }
        case Validity::Assumed:
        {
            return true;
        }
    }
    const auto now = QDateTime::currentDateTimeUtc();
    const auto issued_timestamp = data->yggdrasilToken.issueInstant;
    auto expires_timestamp = data->yggdrasilToken.notAfter;

    if (!expires_timestamp.isValid())
    {
        expires_timestamp = issued_timestamp.addSecs(24 * 3600);
    }
    if (now.secsTo(expires_timestamp) < (12 * 3600))
    {
        return true;
    }
    return false;
}

void MinecraftAccount::fillSession(AuthSessionPtr session)
{
    if (ownsMinecraft() && !hasProfile())
    {
        session->status = AuthSession::RequiresProfileSetup;
    }
    else
    {
        if (session->wants_online)
        {
            session->status = AuthSession::PlayableOnline;
        }
        else
        {
            session->status = AuthSession::PlayableOffline;
        }
    }

    // the user name. you have to have an user name
    // FIXME: not with MSA
    session->username = data->userName();
    // volatile auth token
    session->access_token = data->accessToken();
    // the semi-permanent client token
    session->client_token = data->clientToken();
    // profile name
    session->player_name = data->profileName();
    // profile ID
    session->uuid = data->profileId();
    // account type
    session->user_type = typeString();
    session->authlib_injector_base_url = data->authlibInjectorBaseUrl;
    if (!session->access_token.isEmpty())
    {
        session->session =
            u"token:"_s + data->accessToken() + u":"_s + data->profileId();
    }
    else
    {
        session->session = u"-"_s;
    }
}

void MinecraftAccount::decrementUses()
{
    Usable::decrementUses();
    if (!isInUse())
    {
        Q_EMIT changed();
        // FIXME: we now need a better way to identify accounts...
        qCWarning(lcAuth) << "Profile" << data->profileId() << "is no longer in use.";
    }
}

void MinecraftAccount::incrementUses()
{
    const bool was_in_use = isInUse();
    Usable::incrementUses();
    if (!was_in_use)
    {
        Q_EMIT changed();
        // FIXME: we now need a better way to identify accounts...
        qCWarning(lcAuth) << "Profile" << data->profileId() << "is now in use.";
    }
}

#include "moc_MinecraftAccount.cpp"
