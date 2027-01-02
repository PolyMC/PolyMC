// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "CliRuntime.h"
#include "Dispatch.h"

#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/MinecraftAccount.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QUrl>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

class DeviceCodePrinter final : public QObject
{
    Q_OBJECT
public:
    explicit DeviceCodePrinter(Runtime& rt) : m_rt(rt)
    {
    }

public Q_SLOTS:
    void onVerificationUriAndCode(const QUrl& uri, const QString& code,
                                  int expires)
    {
        if (m_rt.json())
        {
            QJsonObject obj;
            obj[u"event"_s] = u"device-code"_s;
            obj[u"verificationUri"_s] = uri.toString();
            obj[u"userCode"_s] = code;
            obj[u"expiresIn"_s] = expires;
            m_rt.printError(QString::fromUtf8(
                QJsonDocument(obj).toJson(QJsonDocument::Compact)));
            return;
        }
        m_rt.printError(
            u"Open %1 and enter code %2 (expires in %3s)"_s.arg(
                uri.toString(), code, QString::number(expires)));
    }

private:
    Runtime& m_rt;
};

QString accountTypeName(const MinecraftAccount& acc)
{
    if (acc.isMSA())
    {
        return u"msa"_s;
    }
    if (acc.isOffline())
    {
        return u"offline"_s;
    }
    return u"authlib-injector"_s;
}

Result<int> findAccountIndex(const AccountList& list, QStringView query)
{
    const QString needle = query.toString();
    int match_index = -1;
    for (int i = 0; i < list.count(); ++i)
    {
        const auto acc = list.at(i);
        if (!acc)
        {
            continue;
        }
        if (acc->profileId() == needle)
        {
            return i;
        }
        if (acc->profileName() == needle ||
            acc->accountDisplayString() == needle)
        {
            if (match_index >= 0)
            {
                return Unexpected(
                    u"Ambiguous account '%1'; specify profile ID."_s.arg(
                        needle));
            }
            match_index = i;
        }
    }
    if (match_index < 0)
    {
        return Unexpected(u"Account '%1' not found."_s.arg(needle));
    }
    return match_index;
}

int accountList(Runtime& rt)
{
    const auto* list = rt.accounts();
    const auto def = list->defaultAccount();
    QJsonArray arr;
    for (int i = 0; i < list->count(); ++i)
    {
        const auto acc = list->at(i);
        if (!acc)
        {
            continue;
        }
        const bool is_default = (def && def.get() == acc.get());
        const QString type = accountTypeName(*acc);
        if (rt.json())
        {
            QJsonObject obj;
            obj[u"index"_s] = i;
            obj[u"type"_s] = type;
            obj[u"name"_s] = acc->profileName();
            obj[u"profileId"_s] = acc->profileId();
            obj[u"default"_s] = is_default;
            arr.append(obj);
        }
        else
        {
            const QString mark = is_default ? u"*"_s : u" "_s;
            rt.printLine(u"%1 %2\t%3\t%4"_s.arg(mark, type, acc->profileName(),
                                                acc->profileId()));
        }
    }
    if (rt.json())
    {
        rt.printJson(arr);
    }
    return 0;
}

int accountAddOffline(Runtime& rt, const QStringList& args)
{
    if (args.size() != 1)
    {
        return rt.fail(u"Usage: polymc account add-offline <username>"_s, 2);
    }
    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    auto* list = rt.accounts();
#ifdef LAUNCHER_STRICT_DRM
    if (!list->anyAccountIsValid())
    {
        return rt.fail(
            u"Offline accounts require a valid Microsoft account in this build."_s);
    }
#endif

    const QString username = args.first();
    auto account = MinecraftAccount::createOffline(username);
    auto* task = account->loginOffline();
    if (!task)
    {
        return rt.fail(u"Failed to start offline account setup."_s);
    }
    if (const auto res = rt.runTask(*task); !res)
    {
        return rt.fail(res.error());
    }

    list->addAccount(account);
    if (!list->defaultAccount())
    {
        list->setDefaultAccount(account);
    }
    if (!list->saveList())
    {
        return rt.fail(u"Failed to save accounts.json."_s);
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"added"_s] = account->profileName();
        obj[u"type"_s] = u"offline"_s;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Added offline account '%1'"_s.arg(account->profileName()));
    }
    return 0;
}

int accountAddMicrosoft(Runtime& rt, const QStringList& args)
{
    if (!args.isEmpty())
    {
        return rt.fail(u"Usage: polymc account add-microsoft"_s, 2);
    }
    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }
    if (!(rt.capabilities() & LauncherServices::SupportsMSA))
    {
        return rt.fail(u"Microsoft authentication is not configured."_s);
    }

    auto account = MinecraftAccount::createBlankMSA();
    auto* task = account->loginMSA();
    if (!task)
    {
        return rt.fail(u"Failed to start Microsoft device-code login."_s);
    }

    DeviceCodePrinter printer(rt);
    QObject::connect(task, &AccountTask::showVerificationUriAndCode, &printer,
                     &DeviceCodePrinter::onVerificationUriAndCode);

    if (const auto res = rt.runTask(*task); !res)
    {
        return rt.fail(res.error());
    }

    auto* list = rt.accounts();
    list->addAccount(account);
    if (!list->defaultAccount())
    {
        list->setDefaultAccount(account);
    }
    if (!list->saveList())
    {
        return rt.fail(u"Failed to save accounts.json."_s);
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"added"_s] = account->profileName();
        obj[u"profileId"_s] = account->profileId();
        obj[u"type"_s] = u"msa"_s;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(
            u"Signed in as '%1'"_s.arg(account->profileName()));
    }
    return 0;
}

int accountSetDefault(Runtime& rt, const QStringList& args)
{
    if (args.size() != 1)
    {
        return rt.fail(u"Usage: polymc account set-default <account>"_s, 2);
    }
    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    auto* list = rt.accounts();
    const auto idx = findAccountIndex(*list, args.first());
    if (!idx)
    {
        return rt.fail(idx.error(), 3);
    }
    const auto account = list->at(idx.value());
    list->setDefaultAccount(account);
    if (!list->saveList())
    {
        return rt.fail(u"Failed to save accounts.json."_s);
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"default"_s] = account->profileName();
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(
            u"Default account set to '%1'"_s.arg(account->profileName()));
    }
    return 0;
}

int accountRemove(Runtime& rt, const QStringList& args)
{
    if (args.size() != 1)
    {
        return rt.fail(u"Usage: polymc account remove <account>"_s, 2);
    }
    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    auto* list = rt.accounts();
    const auto idx = findAccountIndex(*list, args.first());
    if (!idx)
    {
        return rt.fail(idx.error(), 3);
    }
    const QString name = list->at(idx.value())->profileName();
    list->removeAccount(list->index(idx.value(), 0));
    if (!list->saveList())
    {
        return rt.fail(u"Failed to save accounts.json."_s);
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"removed"_s] = name;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Removed account '%1'"_s.arg(name));
    }
    return 0;
}

}  // namespace

int cmdAccount(Runtime& rt, const QStringList& args)
{
    if (args.isEmpty())
    {
        return rt.fail(
            u"Usage: polymc account <list|add-offline|add-microsoft|set-default|remove>"_s,
            2);
    }
    const QString& action = args.first();
    const QStringList rest = args.sliced(1);

    if (action == "list"_L1)
    {
        return accountList(rt);
    }
    if (action == "add-offline"_L1)
    {
        return accountAddOffline(rt, rest);
    }
    if (action == "add-microsoft"_L1)
    {
        return accountAddMicrosoft(rt, rest);
    }
    if (action == "set-default"_L1)
    {
        return accountSetDefault(rt, rest);
    }
    if (action == "remove"_L1)
    {
        return accountRemove(rt, rest);
    }
    return rt.fail(u"Unknown account action: %1"_s.arg(action), 2);
}

}  // namespace Cli

#include "AccountCommands.moc"
