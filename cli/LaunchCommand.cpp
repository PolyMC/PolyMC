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

#include "launch/LaunchTask.h"
#include "launch/LogModel.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/AuthSession.h"
#include "minecraft/auth/MinecraftAccount.h"
#include "minecraft/launch/MinecraftServerTarget.h"

#include <QJsonObject>
#include <QObject>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

class LaunchRunner final : public QObject
{
    Q_OBJECT
public:
    LaunchRunner(Runtime& rt, LaunchTask& task) : m_rt(rt), m_task(task)
    {
    }

public Q_SLOTS:
    void onReadyForLaunch()
    {
        m_task.proceed();
    }

    void onRowsInserted(const QModelIndex& /*parent*/, int first, int last)
    {
        if (m_rt.json() || m_rt.quiet())
        {
            return;
        }
        LogModel* model = m_task.getLogModel();
        if (!model)
        {
            return;
        }
        for (int row = first; row <= last; ++row)
        {
            m_rt.printLine(model->data(model->index(row, 0), Qt::DisplayRole)
                               .toString());
        }
    }

private:
    Runtime& m_rt;
    LaunchTask& m_task;
};

Result<MinecraftAccountPtr> resolveAccount(Runtime& rt, QStringView profile)
{
    auto* list = rt.accounts();
    if (profile.isEmpty())
    {
        auto def = list->defaultAccount();
        if (!def)
        {
            return Unexpected(
                u"No default account configured (use 'polymc account add-microsoft' or 'add-offline')."_s);
        }
        return def;
    }

    const QString needle = profile.toString();
    if (auto by_id = list->getAccountByProfileId(needle))
    {
        return by_id;
    }
    if (auto by_name = list->getAccountByProfileName(needle))
    {
        return by_name;
    }
    for (int i = 0; i < list->count(); ++i)
    {
        const auto acc = list->at(i);
        if (acc && acc->accountDisplayString() == needle)
        {
            return acc;
        }
    }
    return Unexpected(u"Account '%1' not found."_s.arg(needle));
}

}  // namespace

int cmdLaunch(Runtime& rt, const QStringList& args)
{
    QString target_instance;
    QString profile;
    QString server_addr;
    QString offline_name;
    bool offline = false;
    bool demo = false;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "-a"_L1 || arg == "--profile"_L1) && i + 1 < args.size())
        {
            profile = args.at(++i);
        }
        else if ((arg == "-s"_L1 || arg == "--server"_L1) &&
                 i + 1 < args.size())
        {
            server_addr = args.at(++i);
        }
        else if (arg == "--offline"_L1)
        {
            offline = true;
        }
        else if (arg == "--offline-name"_L1 && i + 1 < args.size())
        {
            offline_name = args.at(++i);
        }
        else if (arg == "--demo"_L1)
        {
            demo = true;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'launch': %1"_s.arg(arg), 2);
        }
        else if (target_instance.isEmpty())
        {
            target_instance = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (target_instance.isEmpty())
    {
        return rt.fail(
            u"Usage: polymc launch <instance> [--profile <acc>] [--server <addr>] [--offline] [--demo]"_s,
            2);
    }
    if (offline && demo)
    {
        return rt.fail(u"Cannot combine --offline and --demo."_s, 2);
    }

    const auto inst_res = rt.findInstance(target_instance);
    if (!inst_res)
    {
        return rt.fail(inst_res.error(), 3);
    }
    const InstancePtr inst = inst_res.value();

    const auto acc_res = resolveAccount(rt, profile);
    if (!acc_res)
    {
        return rt.fail(acc_res.error());
    }
    const MinecraftAccountPtr account = acc_res.value();

#ifdef LAUNCHER_STRICT_DRM
    if ((offline || account->isOffline()) && !rt.accounts()->anyAccountIsValid())
    {
        return rt.fail(
            u"Offline launch requires a valid Microsoft account in this build."_s);
    }
#endif

    const bool online = !offline && !demo && !account->isOffline();
    if (online)
    {
        if (auto* refresh = account->refresh())
        {
            if (const auto res = rt.runTask(*refresh); !res)
            {
                return rt.fail(u"Account refresh failed: %1"_s.arg(res.error()));
            }
            rt.accounts()->saveList();
        }
    }

    if (!account->isOffline() && !demo)
    {
        if (!account->ownsMinecraft())
        {
            return rt.fail(
                u"Account '%1' does not own Minecraft (pass --demo to play demo mode)."_s
                    .arg(account->accountDisplayString()));
        }
        if (online && !account->hasProfile())
        {
            return rt.fail(
                u"Account '%1' does not have a Minecraft profile set up."_s.arg(
                    account->accountDisplayString()));
        }
    }

    auto session = std::make_shared<AuthSession>();
    session->wants_online = online;
    account->fillSession(session);
    if (demo)
    {
        session->MakeDemo();
    }
    else if (!online)
    {
        const QString player =
            offline_name.isEmpty() ? account->profileName() : offline_name;
        session->MakeOffline(player);
    }

    MinecraftServerTargetPtr server_target;
    if (!server_addr.isEmpty())
    {
        const auto parsed = MinecraftServerTarget::parse(server_addr);
        if (parsed.address.isEmpty())
        {
            return rt.fail(u"Invalid server address: %1"_s.arg(server_addr), 2);
        }
        server_target = std::make_shared<MinecraftServerTarget>(parsed);
    }

    auto update_task =
        inst->createUpdateTask(online ? Net::Mode::Online : Net::Mode::Offline);
    if (update_task)
    {
        if (const auto res = rt.runTask(*update_task); !res)
        {
            return rt.fail(u"Instance update failed: %1"_s.arg(res.error()));
        }
    }

    auto* launch_task = inst->createLaunchTask(session, server_target);
    if (!launch_task)
    {
        return rt.fail(u"Failed to create launch task."_s);
    }

    LaunchRunner runner(rt, *launch_task);
    QObject::connect(launch_task, &LaunchTask::readyForLaunch, &runner,
                     &LaunchRunner::onReadyForLaunch);
    if (LogModel* log_model = launch_task->getLogModel())
    {
        QObject::connect(log_model, &QAbstractItemModel::rowsInserted, &runner,
                         &LaunchRunner::onRowsInserted);
    }

    const auto res = rt.runTask(*launch_task);
    const int exit_code = launch_task->exitCode();
    inst->clearLaunchTask();

    if (!res)
    {
        return rt.fail(res.error(), exit_code != 0 ? exit_code : 5);
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"instance"_s] = inst->id();
        obj[u"exitCode"_s] = exit_code;
        rt.printJson(obj);
    }
    return exit_code;
}

}  // namespace Cli

#include "LaunchCommand.moc"
