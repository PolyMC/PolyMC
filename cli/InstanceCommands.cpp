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

#include "BuildConfig.h"
#include "FileSystem.h"
#include "InstanceCopyTask.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "meta/Index.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VanillaInstanceCreationTask.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QProcess>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace
{

QString loaderUidForName(QStringView name)
{
    if (name.compare("forge"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"net.minecraftforge"_s;
    }
    if (name.compare("neoforge"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"net.neoforged.neoforge"_s;
    }
    if (name.compare("fabric"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"net.fabricmc.fabric-loader"_s;
    }
    if (name.compare("quilt"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"org.quiltmc.quilt-loader"_s;
    }
    if (name.compare("liteloader"_L1, Qt::CaseInsensitive) == 0)
    {
        return u"com.mumfrey.liteloader"_s;
    }
    return {};
}

QString resolveGuiExecutable()
{
    const QString bin_dir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_WIN32
    const QString name = QStringLiteral(LAUNCHER_GUI_BINARY_NAME ".exe");
#elif defined(Q_OS_MACOS)
    const QString name = QString::fromUtf8(BuildConfig.LAUNCHER_NAME);
#else
    const QString name = QStringLiteral(LAUNCHER_GUI_BINARY_NAME);
#endif
    const QString sibling = FS::pathCombine(bin_dir, name);
    if (QFileInfo::exists(sibling))
    {
        return sibling;
    }
    return name;
}

Result<BaseVersionPtr> resolveMetaVersion(Runtime& rt, const QString& uid,
                                          const QString& requested,
                                          const QString& mc_version)
{
    auto* index = rt.metadataIndex();
    auto list = index->get(uid);
    if (!list)
    {
        return Unexpected(u"Unknown metadata component: %1"_s.arg(uid));
    }
    if (auto* load_task = list->getLoadTask())
    {
        PTRY(rt.runTask(*load_task));
    }

    if (!requested.isEmpty())
    {
        for (int i = 0; i < list->count(); ++i)
        {
            const auto ver = list->at(i);
            if (ver && ver->descriptor() == requested)
            {
                return ver;
            }
        }
        return Unexpected(
            u"Version '%1' not found for %2"_s.arg(requested, uid));
    }

    // Pick recommended (or first) version matching mc_version when required.
    BaseVersionPtr fallback;
    for (int i = 0; i < list->count(); ++i)
    {
        const auto ver = list->at(i);
        const auto meta_ver = std::dynamic_pointer_cast<Meta::Version>(ver);
        if (!meta_ver)
        {
            continue;
        }
        if (!mc_version.isEmpty())
        {
            bool matches_mc = false;
            const auto& reqs = meta_ver->required();
            if (reqs.empty())
            {
                matches_mc = true;
            }
            for (const auto& req : reqs)
            {
                if (req.uid == "net.minecraft"_L1 &&
                    (req.equalsVersion == mc_version ||
                     req.suggests == mc_version))
                {
                    matches_mc = true;
                    break;
                }
            }
            if (!matches_mc)
            {
                continue;
            }
        }
        if (meta_ver->isRecommended())
        {
            return ver;
        }
        if (!fallback)
        {
            fallback = ver;
        }
    }
    if (fallback)
    {
        return fallback;
    }
    return Unexpected(
        u"No compatible version found for %1 (Minecraft %2)"_s.arg(uid,
                                                                   mc_version));
}

}  // namespace

int cmdGui(Runtime& rt, const QStringList& args)
{
    const QString exe = resolveGuiExecutable();
    QStringList fwd = args;
    if (!fwd.contains(u"-d"_s) && !fwd.contains(u"--dir"_s))
    {
        fwd.prepend(rt.dataDir());
        fwd.prepend(u"-d"_s);
    }
    if (!QProcess::startDetached(exe, fwd))
    {
        return rt.fail(u"Failed to start GUI executable: %1"_s.arg(exe));
    }
    return 0;
}

int cmdInfo(Runtime& rt, const QStringList& args)
{
    if (!args.isEmpty())
    {
        return rt.fail(u"Unexpected arguments for 'info'"_s, 2);
    }
    const bool running = rt.isOtherInstanceRunning();
    if (rt.json())
    {
        QJsonObject obj;
        obj[u"name"_s] = QString::fromUtf8(BuildConfig.LAUNCHER_DISPLAYNAME);
        obj[u"version"_s] = QString::fromUtf8(BuildConfig.printableVersionString());
        obj[u"dataDir"_s] = rt.dataDir();
        obj[u"running"_s] = running;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"%1 %2"_s.arg(QString::fromUtf8(BuildConfig.LAUNCHER_DISPLAYNAME),
                                    QString::fromUtf8(BuildConfig.printableVersionString())));
        rt.printLine(u"Data dir: %1"_s.arg(rt.dataDir()));
        rt.printLine(u"Running:  %1"_s.arg(running ? u"yes"_s : u"no"_s));
    }
    return 0;
}

int cmdList(Runtime& rt, const QStringList& args)
{
    QString group_filter;
    for (qsizetype i = 0; i < args.size(); ++i)
    {
        if ((args.at(i) == "-g"_L1 || args.at(i) == "--group"_L1) &&
            i + 1 < args.size())
        {
            group_filter = args.at(++i);
        }
        else
        {
            return rt.fail(u"Unknown option for 'list': %1"_s.arg(args.at(i)),
                           2);
        }
    }

    auto* list = rt.instances();
    QJsonArray arr;
    for (int i = 0; i < list->count(); ++i)
    {
        const auto inst = list->at(i);
        if (!inst)
        {
            continue;
        }
        const QString group = list->getInstanceGroup(inst->id());
        if (!group_filter.isEmpty() && group != group_filter)
        {
            continue;
        }
        QString mc_ver;
        if (auto* profile = inst->getPackProfile())
        {
            if (profile->load())
            {
                if (const auto* comp =
                        profile->getComponent(u"net.minecraft"_s))
                {
                    mc_ver = comp->getVersion();
                    if (mc_ver.isEmpty())
                    {
                        mc_ver = comp->m_version;
                    }
                }
            }
        }
        if (rt.json())
        {
            QJsonObject obj;
            obj[u"id"_s] = inst->id();
            obj[u"name"_s] = inst->name();
            obj[u"minecraft"_s] = mc_ver;
            obj[u"group"_s] = group;
            arr.append(obj);
        }
        else
        {
            QString line = u"%1\t%2"_s.arg(inst->id(), inst->name());
            if (!mc_ver.isEmpty())
            {
                line += u"\t" + mc_ver;
            }
            if (!group.isEmpty())
            {
                line += u"\t[" + group + u"]";
            }
            rt.printLine(line);
        }
    }
    if (rt.json())
    {
        rt.printJson(arr);
    }
    return 0;
}

int cmdCreate(Runtime& rt, const QStringList& args)
{
    QString name;
    QString mc_version;
    QString loader_name;
    QString loader_version;
    QString group;

    for (qsizetype i = 0; i < args.size(); ++i)
    {
        const QString& arg = args.at(i);
        if ((arg == "--mc"_L1 || arg == "-m"_L1 || arg == "--minecraft"_L1) &&
            i + 1 < args.size())
        {
            mc_version = args.at(++i);
        }
        else if ((arg == "--loader"_L1 || arg == "-l"_L1) &&
                 i + 1 < args.size())
        {
            loader_name = args.at(++i);
        }
        else if (arg == "--loader-version"_L1 && i + 1 < args.size())
        {
            loader_version = args.at(++i);
        }
        else if ((arg == "--group"_L1 || arg == "-g"_L1) &&
                 i + 1 < args.size())
        {
            group = args.at(++i);
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'create': %1"_s.arg(arg), 2);
        }
        else if (name.isEmpty())
        {
            name = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (name.isEmpty() || mc_version.isEmpty())
    {
        return rt.fail(u"Usage: polymc create <name> --mc <version>"_s, 2);
    }

    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    const auto mc_res =
        resolveMetaVersion(rt, u"net.minecraft"_s, mc_version, {});
    if (!mc_res)
    {
        return rt.fail(mc_res.error());
    }

    std::unique_ptr<VanillaCreationTask> task;
    if (!loader_name.isEmpty())
    {
        const QString uid = loaderUidForName(loader_name);
        if (uid.isEmpty())
        {
            return rt.fail(u"Unknown loader: %1"_s.arg(loader_name), 2);
        }
        const auto loader_res =
            resolveMetaVersion(rt, uid, loader_version, mc_version);
        if (!loader_res)
        {
            return rt.fail(loader_res.error());
        }
        task = std::make_unique<VanillaCreationTask>(mc_res.value(), uid,
                                                     loader_res.value());
    }
    else
    {
        task = std::make_unique<VanillaCreationTask>(mc_res.value());
    }

    task->setName(name);
    task->setGroup(group);
    auto* list = rt.instances();
    auto wrapped = list->wrapInstanceTask(task.release());
    if (const auto res = rt.runTask(*wrapped); !res)
    {
        return rt.fail(res.error());
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"created"_s] = name;
        obj[u"minecraft"_s] = mc_version;
        if (!group.isEmpty())
        {
            obj[u"group"_s] = group;
        }
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Created instance '%1' (Minecraft %2)"_s.arg(name,
                                                                   mc_version));
    }
    return 0;
}

int cmdCopy(Runtime& rt, const QStringList& args)
{
    QString source;
    QString name;
    bool copy_saves = true;
    bool keep_playtime = false;

    for (const QString& arg : args)
    {
        if (arg == "--no-saves"_L1)
        {
            copy_saves = false;
        }
        else if (arg == "--keep-playtime"_L1)
        {
            keep_playtime = true;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'copy': %1"_s.arg(arg), 2);
        }
        else if (source.isEmpty())
        {
            source = arg;
        }
        else if (name.isEmpty())
        {
            name = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (source.isEmpty() || name.isEmpty())
    {
        return rt.fail(u"Usage: polymc copy <source> <name>"_s, 2);
    }

    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    const auto inst_res = rt.findInstance(source);
    if (!inst_res)
    {
        return rt.fail(inst_res.error(), 3);
    }

    auto* copy_task =
        new InstanceCopyTask(inst_res.value(), copy_saves, keep_playtime);
    copy_task->setName(name);
    auto wrapped = rt.instances()->wrapInstanceTask(copy_task);
    if (const auto res = rt.runTask(*wrapped); !res)
    {
        return rt.fail(res.error());
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"copiedFrom"_s] = inst_res.value()->id();
        obj[u"name"_s] = name;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(
            u"Copied '%1' to '%2'"_s.arg(inst_res.value()->id(), name));
    }
    return 0;
}

int cmdDelete(Runtime& rt, const QStringList& args)
{
    QString target;
    bool permanent = false;

    for (const QString& arg : args)
    {
        if (arg == "--permanent"_L1)
        {
            permanent = true;
        }
        else if (arg.startsWith(u'-'))
        {
            return rt.fail(u"Unknown option for 'delete': %1"_s.arg(arg), 2);
        }
        else if (target.isEmpty())
        {
            target = arg;
        }
        else
        {
            return rt.fail(u"Unexpected argument: %1"_s.arg(arg), 2);
        }
    }

    if (target.isEmpty())
    {
        return rt.fail(u"Usage: polymc delete <instance> [--permanent]"_s, 2);
    }

    if (const auto lock = rt.acquireWriteLock(); !lock)
    {
        return rt.fail(lock.error(), 7);
    }

    const auto inst_res = rt.findInstance(target);
    if (!inst_res)
    {
        return rt.fail(inst_res.error(), 3);
    }

    const QString id = inst_res.value()->id();
    auto* list = rt.instances();
    if (permanent)
    {
        list->deleteInstance(id);
    }
    else
    {
        list->trashInstance(id);
    }

    if (list->getInstanceById(id) != nullptr)
    {
        return rt.fail(u"Failed to delete instance '%1'"_s.arg(id));
    }

    if (rt.json())
    {
        QJsonObject obj;
        obj[u"deleted"_s] = id;
        obj[u"permanent"_s] = permanent;
        rt.printJson(obj);
    }
    else
    {
        rt.printLine(u"Deleted instance '%1'"_s.arg(id));
    }
    return 0;
}

}  // namespace Cli
