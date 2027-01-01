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

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include "DesktopShortcut.h"
#include "FileSystem.h"
#include "InstanceCopyTask.h"
#include "InstanceList.h"
#include "InstanceOperations.h"
#include "InstanceStaging.h"
#include "InstanceTestUtils.h"
#include "icons/IconList.h"
#include "meta/Version.h"
#include "meta/VersionList.h"
#include "minecraft/Component.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "minecraft/VanillaInstanceCreationTask.h"
#include "settings/SettingsObject.h"

#if defined(Q_OS_UNIX)
#include <sys/stat.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;
using InstanceTestUtils::createManualInstance;
using InstanceTestUtils::makeGlobalSettings;
#if defined(Q_OS_UNIX) && !defined(Q_OS_MACOS)
using InstanceTestUtils::ScopedEnvVar;
#endif
using InstanceTestUtils::ScopedReadOnlyFile;

namespace
{

bool runTaskAndWait(Task* task, int timeout_ms = 5000)
{
    QSignalSpy finished_spy(task, &Task::finished);
    task->start();
    if (finished_spy.isEmpty() && !finished_spy.wait(timeout_ms))
    {
        return false;
    }
    return task->wasSuccessful();
}

}  // namespace

class InstanceOperationsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_metadata_edits_and_list_summary()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());

        QVERIFY(createManualInstance(inst_dir, u"alpha-id"_s, u"Shared Name"_s,
                                     u"1.20.4"_s,
                                     u"net.fabricmc.fabric-loader"_s,
                                     u"0.15.11"_s));
        QVERIFY(createManualInstance(inst_dir, u"beta-id"_s, u"Shared Name"_s,
                                     u"1.21.1"_s));
        QVERIFY(createManualInstance(inst_dir, u"gamma-id"_s, u"Unique Name"_s,
                                     u"1.12.2"_s, u"net.minecraftforge"_s,
                                     u"14.23.5.2860"_s, true));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        QCOMPARE(list.count(), 3);

        const auto alpha = list.getInstanceById(u"alpha-id"_s);
        QVERIFY(alpha != nullptr);

        // Rename, group, icon, notes
        const auto renamed =
            InstanceOperations::renameInstance(*alpha, u"  Alpha  ");
        QVERIFY(renamed.hasValue());
        QCOMPARE(renamed.value(), u"Alpha"_s);
        QCOMPARE(alpha->name(), u"Alpha"_s);
        QVERIFY(!InstanceOperations::renameInstance(*alpha, u"   ").hasValue());
        QVERIFY(!InstanceOperations::renameInstance(*alpha, u"a\nb").hasValue());
        QVERIFY(
            !InstanceOperations::validateInstanceName(u"a\tb").hasValue());
        QVERIFY(
            !InstanceOperations::validateInstanceName(u"a\x1b" "b").hasValue());
        QVERIFY(
            !InstanceOperations::validateInstanceName(u"a\x7f" "b").hasValue());
        QVERIFY(
            !InstanceOperations::validateGroupName(u"grp\x1b" "x").hasValue());
        QVERIFY(
            !InstanceOperations::validateGroupName(u"grp\x7f").hasValue());

        const auto grouped = InstanceOperations::setInstanceGroup(
            list, u"alpha-id"_s, u"  Modded   Packs  ");
        QVERIFY(grouped.hasValue());
        QCOMPARE(grouped.value(), u"Modded Packs"_s);
        QCOMPARE(list.getInstanceGroup(u"alpha-id"_s), u"Modded Packs"_s);

        // Icon validation against IconList
        const QString builtin_icons_dir =
            FS::pathCombine(temp.path(), u"builtin-icons"_s);
        const QString icons_dir = FS::pathCombine(temp.path(), u"icons"_s);
        QVERIFY(FS::ensureFolderPathExists(builtin_icons_dir));
        QVERIFY(FS::ensureFolderPathExists(icons_dir));
        QVERIFY(
            FS::write(FS::pathCombine(builtin_icons_dir, u"grass.svg"_s), ""));
        QVERIFY(FS::write(FS::pathCombine(builtin_icons_dir, u"fabric.svg"_s),
                          ""));
        IconList icons({builtin_icons_dir}, icons_dir);
        QVERIFY(
            InstanceOperations::setInstanceIcon(*alpha, icons, u"fabric"_s)
                .hasValue());
        QCOMPARE(alpha->iconKey(), u"fabric"_s);
        QVERIFY(
            InstanceOperations::setInstanceIcon(*alpha, icons, u"default"_s)
                .hasValue());
        QVERIFY(
            !InstanceOperations::setInstanceIcon(*alpha, icons, u"nonexistent"_s)
                 .hasValue());
        const auto blank_icon =
            InstanceOperations::validateIconKey(icons, u"   "_s);
        QVERIFY(!blank_icon.hasValue());
        QCOMPARE(blank_icon.error().kind,
                 InstanceOperations::ErrorKind::InvalidInput);

        // Multiline notes allowed, NUL rejected
        QVERIFY(
            InstanceOperations::setInstanceNotes(*alpha, u"Line 1\nLine 2"_s)
                .hasValue());
        QCOMPARE(alpha->notes(), u"Line 1\nLine 2"_s);
        QString nul_notes = u"a"_s;
        nul_notes.append(QChar(u'\0'));
        nul_notes.append(u"b"_s);
        QVERIFY(
            !InstanceOperations::setInstanceNotes(*alpha, nul_notes).hasValue());

        // Listing summary (sorted by ID, disabled loader ignored)
        const auto summaries = InstanceOperations::listInstances(list);
        QCOMPARE(summaries.size(), 3);
        QCOMPARE(summaries[0].id, u"alpha-id"_s);
        QCOMPARE(summaries[0].name, u"Alpha"_s);
        QCOMPARE(summaries[0].minecraft_version, u"1.20.4"_s);
        QCOMPARE(summaries[0].loaders.size(), 1);
        QCOMPARE(summaries[0].loaders[0].name, u"fabric"_s);
        QCOMPARE(summaries[0].loaders[0].version, u"0.15.11"_s);
        QCOMPARE(summaries[0].group, u"Modded Packs"_s);

        QCOMPARE(summaries[1].id, u"beta-id"_s);
        QCOMPARE(summaries[1].minecraft_version, u"1.21.1"_s);
        QVERIFY(summaries[1].loaders.isEmpty());

        QCOMPARE(summaries[2].id, u"gamma-id"_s);
        QCOMPARE(summaries[2].minecraft_version, u"1.12.2"_s);
        QVERIFY(summaries[2].loaders.isEmpty());

        // Clearing group persists
        QVERIFY(
            InstanceOperations::setInstanceGroup(list, u"alpha-id"_s, u"")
                .hasValue());
        QVERIFY(list.getInstanceGroup(u"alpha-id"_s).isEmpty());
    }

    void test_create_and_copy_instance()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        auto mc_ver = std::make_shared<Meta::Version>(u"net.minecraft"_s,
                                                      u"1.20.4"_s);
        auto fabric_ver = std::make_shared<Meta::Version>(
            u"net.fabricmc.fabric-loader"_s, u"0.16.0"_s);

        auto* create_task = new VanillaCreationTask(
            mc_ver, u"net.fabricmc.fabric-loader"_s, fabric_ver);
        create_task->setName(u"Survival Pack"_s);
        create_task->setGroup(u"Main"_s);
        create_task->setIcon(u"default"_s);

        unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(create_task));
        auto* staging = qobject_cast<InstanceStaging*>(wrapped.get());
        QVERIFY(staging != nullptr);
        QVERIFY(runTaskAndWait(wrapped.get()));

        const QString created_id = staging->committedInstanceId();
        QVERIFY(!created_id.isEmpty());
        const auto created = list.getInstanceById(created_id);
        QVERIFY(created != nullptr);
        QCOMPARE(created->name(), u"Survival Pack"_s);
        QCOMPARE(list.getInstanceGroup(created_id), u"Main"_s);

        // Freshly created instance (no cachedVersion yet) must still report MC
        // version and loader accurately
        const auto summary =
            InstanceOperations::summarizeInstance(list, *created);
        QCOMPARE(summary.minecraft_version, u"1.20.4"_s);
        QCOMPARE(summary.loaders.size(), 1);
        QCOMPARE(summary.loaders[0].name, u"fabric"_s);
        QCOMPARE(summary.loaders[0].version, u"0.16.0"_s);

        // Copy instance without saves
        QVERIFY(FS::write(
            FS::pathCombine(created->gameRoot(), u"saves"_s, u"world"_s,
                            u"level.dat"_s),
            "save-data"));
        QVERIFY(FS::write(
            FS::pathCombine(created->gameRoot(), u"options.txt"_s),
            "fov:1.0\n"));

        auto* copy_task = new InstanceCopyTask(created, false, false);
        copy_task->setName(u"Survival Clone"_s);
        copy_task->setGroup(u"Backups"_s);
        copy_task->setIcon(u"default"_s);

        unique_qobject_ptr<Task> wrapped_copy(list.wrapInstanceTask(copy_task));
        auto* copy_staging = qobject_cast<InstanceStaging*>(wrapped_copy.get());
        QVERIFY(copy_staging != nullptr);
        QVERIFY(runTaskAndWait(wrapped_copy.get()));

        const QString copy_id = copy_staging->committedInstanceId();
        QVERIFY(!copy_id.isEmpty());
        QVERIFY(copy_id != created_id);
        const auto copied = list.getInstanceById(copy_id);
        QVERIFY(copied != nullptr);
        QCOMPARE(copied->name(), u"Survival Clone"_s);
        QCOMPARE(list.getInstanceGroup(copy_id), u"Backups"_s);
        QVERIFY(QFileInfo::exists(
            FS::pathCombine(copied->gameRoot(), u"options.txt"_s)));
        QVERIFY(!QFileInfo::exists(FS::pathCombine(
            copied->gameRoot(), u"saves"_s, u"world"_s, u"level.dat"_s)));
    }

    void test_mod_loader_selection_and_compatibility()
    {
        const auto* forge = InstanceOperations::findModLoader(u"forge");
        const auto* neoforge = InstanceOperations::findModLoader(u"NeoForge");
        const auto* fabric = InstanceOperations::findModLoader(
            u"net.fabricmc.fabric-loader");
        const auto* quilt = InstanceOperations::findModLoader(u"quilt");
        const auto* liteloader = InstanceOperations::findModLoader(u"liteloader");
        QVERIFY(forge != nullptr);
        QVERIFY(neoforge != nullptr);
        QVERIFY(fabric != nullptr);
        QVERIFY(quilt != nullptr);
        QVERIFY(liteloader != nullptr);
        QVERIFY(InstanceOperations::findModLoader(u"net.neoforged") == neoforge);
        QVERIFY(InstanceOperations::findModLoader(u"unknown") == nullptr);

        QVERIFY(InstanceOperations::isLoaderCompatibleWithMinecraft(*neoforge,
                                                                    u"1.20.1"_s));
        QVERIFY(!InstanceOperations::isLoaderCompatibleWithMinecraft(
            *neoforge, u"1.20"_s));
        QVERIFY(InstanceOperations::isLoaderCompatibleWithMinecraft(*fabric,
                                                                    u"1.14"_s));
        QVERIFY(!InstanceOperations::isLoaderCompatibleWithMinecraft(
            *fabric, u"1.13.2"_s));
        QVERIFY(InstanceOperations::isLoaderCompatibleWithMinecraft(*liteloader,
                                                                    u"1.12.2"_s));
        QVERIFY(!InstanceOperations::isLoaderCompatibleWithMinecraft(
            *liteloader, u"1.13"_s));

        // Build offline Meta::VersionList for Forge
        const QByteArray forge_json = R"({
            "formatVersion": 1,
            "name": "Forge",
            "uid": "net.minecraftforge",
            "versions": [
                {
                    "version": "47.2.0",
                    "releaseTime": "2023-10-01T00:00:00+00:00",
                    "recommended": true,
                    "requires": [{"uid": "net.minecraft", "equals": "1.20.1"}]
                },
                {
                    "version": "47.2.20",
                    "releaseTime": "2024-01-01T00:00:00+00:00",
                    "recommended": false,
                    "requires": [{"uid": "net.minecraft", "equals": "1.20.1"}]
                },
                {
                    "version": "49.0.30",
                    "releaseTime": "2024-02-01T00:00:00+00:00",
                    "recommended": false,
                    "requires": [{"uid": "net.minecraft", "equals": "1.20.4"}]
                }
            ]
        })";
        const auto doc = QJsonDocument::fromJson(forge_json);
        QVERIFY(doc.isObject());
        Meta::VersionList forge_list(u"net.minecraftforge"_s);
        QVERIFY(forge_list.parse(doc.object()).hasValue());

        // Recommended version chosen for 1.20.1
        const auto rec = InstanceOperations::selectComponentVersion(
            forge_list, u"forge", u"1.20.1"_s);
        QVERIFY(rec.hasValue());
        QCOMPARE(rec.value()->descriptor(), u"47.2.0"_s);

        // Newest fallback when none recommended for 1.20.4
        const auto latest = InstanceOperations::selectComponentVersion(
            forge_list, u"forge", u"1.20.4"_s);
        QVERIFY(latest.hasValue());
        QCOMPARE(latest.value()->descriptor(), u"49.0.30"_s);

        // Release type preferred over newer beta/snapshot when none recommended
        const QByteArray release_pref_json = R"({
            "formatVersion": 1,
            "name": "NeoForge",
            "uid": "net.neoforged.neoforge",
            "versions": [
                {
                    "version": "21.1.50",
                    "type": "release",
                    "releaseTime": "2024-08-01T00:00:00+00:00",
                    "recommended": false,
                    "requires": [{"uid": "net.minecraft", "equals": "1.21.1"}]
                },
                {
                    "version": "21.1.60-beta",
                    "type": "beta",
                    "releaseTime": "2024-09-01T00:00:00+00:00",
                    "recommended": false,
                    "requires": [{"uid": "net.minecraft", "equals": "1.21.1"}]
                }
            ]
        })";
        const auto rel_doc = QJsonDocument::fromJson(release_pref_json);
        QVERIFY(rel_doc.isObject());
        Meta::VersionList nf_list(u"net.neoforged.neoforge"_s);
        QVERIFY(nf_list.parse(rel_doc.object()).hasValue());
        const auto rel_pick = InstanceOperations::selectComponentVersion(
            nf_list, u"neoforge", u"1.21.1"_s);
        QVERIFY(rel_pick.hasValue());
        QCOMPARE(rel_pick.value()->descriptor(), u"21.1.50"_s);

        // Explicit compatible version works
        const auto explicit_ok = InstanceOperations::selectComponentVersion(
            forge_list, u"forge", u"1.20.1"_s, u"47.2.20"_s);
        QVERIFY(explicit_ok.hasValue());
        QCOMPARE(explicit_ok.value()->descriptor(), u"47.2.20"_s);

        // Explicit version for wrong MC version rejected
        QVERIFY(!InstanceOperations::selectComponentVersion(
                     forge_list, u"forge", u"1.20.1"_s, u"49.0.30"_s)
                     .hasValue());

        // Missing version and MC with no Forge entries rejected
        QVERIFY(!InstanceOperations::selectComponentVersion(
                     forge_list, u"forge", u"1.20.1"_s, u"99.0.0"_s)
                     .hasValue());
        QVERIFY(!InstanceOperations::selectComponentVersion(
                     forge_list, u"forge", u"1.19.4"_s)
                     .hasValue());
    }

    void test_component_operations()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"comp-test"_s, u"Comp Test"_s,
                                     u"1.20.4"_s));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"comp-test"_s);
        QVERIFY(inst != nullptr);

        // List initial components
        const auto initial = InstanceOperations::listComponents(*inst);
        QVERIFY(initial.hasValue());
        QCOMPARE(initial.value().size(), 1);
        QCOMPARE(initial.value()[0].uid, u"net.minecraft"_s);
        QCOMPARE(initial.value()[0].version, u"1.20.4"_s);
        QVERIFY(initial.value()[0].important);
        QVERIFY(!initial.value()[0].removable);

        // Add Fabric via alias
        const auto added =
            InstanceOperations::addComponent(*inst, u"fabric", u"0.16.0"_s);
        QVERIFY(added.hasValue());
        QCOMPARE(added.value(), u"net.fabricmc.fabric-loader"_s);

        // Duplicate add rejected
        const auto dup =
            InstanceOperations::addComponent(*inst, u"fabric", u"0.16.1"_s);
        QVERIFY(!dup.hasValue());
        QCOMPARE(dup.error().kind,
                 InstanceOperations::ErrorKind::AlreadyExists);

        // Incompatible loader rejected (LiteLoader on 1.20.4)
        const auto incompat = InstanceOperations::addComponent(
            *inst, u"liteloader", u"1.12.2-SNAPSHOT"_s);
        QVERIFY(!incompat.hasValue());
        QCOMPARE(incompat.error().kind,
                 InstanceOperations::ErrorKind::InvalidInput);

        // Set version of existing component (also keeps cachedVersion in sync)
        const auto updated = InstanceOperations::setComponentVersion(
            *inst, u"fabric", u"0.16.5"_s);
        QVERIFY(updated.hasValue());
        QCOMPARE(inst->getPackProfile()->getComponentVersion(
                     u"net.fabricmc.fabric-loader"_s),
                 u"0.16.5"_s);

        // Set version of missing component rejected
        const auto missing_set = InstanceOperations::setComponentVersion(
            *inst, u"forge", u"49.0.0"_s);
        QVERIFY(!missing_set.hasValue());
        QCOMPARE(missing_set.error().kind,
                 InstanceOperations::ErrorKind::NotFound);

        // Unsafe UID / version rejected
        QVERIFY(!InstanceOperations::addComponent(*inst, u"../evil", u"1.0"_s)
                     .hasValue());
        QVERIFY(!InstanceOperations::setComponentVersion(*inst, u"minecraft",
                                                         u"../1.0"_s)
                     .hasValue());

        // Add empty custom component
        const auto empty_res = InstanceOperations::addEmptyComponent(
            *inst, u"org.example.custom"_s, u"My Custom Patch"_s);
        QVERIFY(empty_res.hasValue());
        QVERIFY(QFileInfo::exists(FS::pathCombine(
            inst->instanceRoot(), u"patches"_s, u"org.example.custom.json"_s)));

        // Removing important net.minecraft must fail
        const auto rm_mc =
            InstanceOperations::removeComponent(*inst, u"minecraft");
        QVERIFY(!rm_mc.hasValue());
        QCOMPARE(rm_mc.error().kind,
                 InstanceOperations::ErrorKind::NotRemovable);

        // Removing fabric succeeds
        const auto rm_fabric =
            InstanceOperations::removeComponent(*inst, u"fabric");
        QVERIFY(rm_fabric.hasValue());

        // Reload in a fresh InstanceList and verify persistence
        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        const auto inst2 = reloaded.getInstanceById(u"comp-test"_s);
        QVERIFY(inst2 != nullptr);
        const auto after = InstanceOperations::listComponents(*inst2);
        QVERIFY(after.hasValue());
        QCOMPARE(after.value().size(), 2);
        QCOMPARE(after.value()[0].uid, u"net.minecraft"_s);
        QCOMPARE(after.value()[1].uid, u"org.example.custom"_s);
    }

    void test_custom_patch_components()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"patch-inst"_s, u"Patch Inst"_s,
                                     u"1.20.4"_s));

        const QString inst_root = FS::pathCombine(inst_dir, u"patch-inst"_s);
        const QString mc_patch =
            FS::pathCombine(inst_root, u"patches"_s, u"net.minecraft.json"_s);
        QVERIFY(FS::write(
            mc_patch,
            R"({"formatVersion":1,"name":"Custom MC","uid":"net.minecraft","version":"1.20.4-custom"})"));

        // Add a patch-only custom component and a local jarmod component
        const QString empty_patch = FS::pathCombine(
            inst_root, u"patches"_s, u"org.example.patchonly.json"_s);
        QVERIFY(FS::write(
            empty_patch,
            R"({"formatVersion":1,"name":"Only Patch","uid":"org.example.patchonly","version":"1"})"));

        const QString jar_path =
            FS::pathCombine(inst_root, u"jarmods"_s, u"demo.jar"_s);
        QVERIFY(FS::write(jar_path, "fake-jar-bytes"));
        const QString jarmod_patch = FS::pathCombine(
            inst_root, u"patches"_s, u"org.multimc.jarmod.demo.json"_s);
        QVERIFY(FS::write(
            jarmod_patch,
            R"({
                "formatVersion": 1,
                "name": "Demo Jarmod",
                "uid": "org.multimc.jarmod.demo",
                "jarMods": [
                    {
                        "MMC-displayname": "demo",
                        "MMC-filename": "demo.jar",
                        "MMC-hint": "local",
                        "name": "org.multimc.jarmods:demo:1"
                    }
                ]
            })"));

        const QByteArray pack_json = R"({
            "formatVersion": 1,
            "components": [
                {"uid": "net.minecraft", "version": "1.20.4", "important": true, "cachedName": "Minecraft", "cachedVersion": "1.20.4"},
                {"uid": "org.example.patchonly", "cachedName": "Only Patch", "cachedVersion": "1"},
                {"uid": "org.multimc.jarmod.demo", "cachedName": "Demo Jarmod"}
            ]
        })";
        QVERIFY(FS::write(FS::pathCombine(inst_root, u"mmc-pack.json"_s),
                              pack_json));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"patch-inst"_s);
        QVERIFY(inst != nullptr);

        // 1. component-list must recognize local patch files as custom
        const auto comps = InstanceOperations::listComponents(*inst);
        QVERIFY(comps.hasValue());
        QCOMPARE(comps.value().size(), 3);
        QVERIFY(comps.value()[0].custom);
        QCOMPARE(comps.value()[0].name, u"Custom MC"_s);
        QCOMPARE(comps.value()[0].version, u"1.20.4-custom"_s);
        QVERIFY(comps.value()[1].custom);
        QVERIFY(comps.value()[2].custom);

        // 2. component-set on patch-only component must be refused and keep patch file
        const auto set_patch_only = InstanceOperations::setComponentVersion(
            *inst, u"org.example.patchonly", u"2.0"_s);
        QVERIFY(!set_patch_only.hasValue());
        QCOMPARE(set_patch_only.error().kind,
                 InstanceOperations::ErrorKind::InvalidInput);
        QVERIFY(QFileInfo::exists(empty_patch));

        // 3. component-set on customized metadata component must remove patch file
        const auto set_mc = InstanceOperations::setComponentVersion(
            *inst, u"minecraft", u"1.21.1"_s);
        QVERIFY(set_mc.hasValue());
        QVERIFY(!QFileInfo::exists(mc_patch));

        // 4. component-remove on jarmod must remove both patch json and jarmods/demo.jar
        const auto rm_jarmod = InstanceOperations::removeComponent(
            *inst, u"org.multimc.jarmod.demo");
        QVERIFY(rm_jarmod.hasValue());
        QVERIFY(!QFileInfo::exists(jarmod_patch));
        QVERIFY(!QFileInfo::exists(jar_path));

        // Reload and verify net.minecraft is no longer custom and uses 1.21.1
        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        const auto inst2 = reloaded.getInstanceById(u"patch-inst"_s);
        QVERIFY(inst2 != nullptr);
        const auto after = InstanceOperations::listComponents(*inst2);
        QVERIFY(after.hasValue());
        QCOMPARE(after.value().size(), 2);
        QCOMPARE(after.value()[0].uid, u"net.minecraft"_s);
        QCOMPARE(after.value()[0].name, u"net.minecraft"_s);
        QCOMPARE(after.value()[0].version, u"1.21.1"_s);
        QVERIFY(!after.value()[0].custom);
    }

    void test_instance_settings_allowlist_and_overrides()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"cfg-test"_s, u"Cfg Test"_s,
                                     u"1.20.4"_s));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"cfg-test"_s);
        QVERIFY(inst != nullptr);

        // Unknown / non-allowlisted key rejected
        QVERIFY(!InstanceOperations::getInstanceSetting(*inst, u"ManagedPack")
                     .hasValue());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"ManagedPack",
                                                        u"true"_s)
                     .hasValue());

        // Initial memory inherits global defaults (512 / 4096)
        const auto min_init =
            InstanceOperations::getInstanceSetting(*inst, u"min-memory");
        QVERIFY(min_init.hasValue());
        QCOMPARE(min_init.value().value.toInt(), 512);
        QVERIFY(!min_init.value().overridden);

        // Invalid memory values rejected
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"min-memory",
                                                        u"abc"_s)
                     .hasValue());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"min-memory",
                                                        u"0"_s)
                     .hasValue());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"max-memory",
                                                        u"4"_s)
                     .hasValue());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"min-memory",
                                                        u"8192"_s)
                     .hasValue());  // > global max 4096
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"max-memory",
                                                        u"256"_s)
                     .hasValue());  // < global min 512
        QVERIFY(!inst->settings()->get(u"OverrideMemory"_s).toBool());

        // Valid memory updates enable OverrideMemory
        const auto set_max = InstanceOperations::setInstanceSetting(
            *inst, u"max-memory", u"8192"_s);
        QVERIFY(set_max.hasValue());
        QCOMPARE(set_max.value().value.toInt(), 8192);
        QVERIFY(set_max.value().overridden);
        QVERIFY(inst->settings()->get(u"OverrideMemory"_s).toBool());

        const auto set_min = InstanceOperations::setInstanceSetting(
            *inst, u"min-memory", u"2048"_s);
        QVERIFY(set_min.hasValue());
        QCOMPARE(set_min.value().value.toInt(), 2048);

        // Resetting only min-memory keeps OverrideMemory active for max-memory
        const auto reset_min =
            InstanceOperations::resetInstanceSetting(*inst, u"min-memory");
        QVERIFY(reset_min.hasValue());
        QVERIFY(!reset_min.value().overridden);
        QCOMPARE(reset_min.value().value.toInt(), 512);
        QVERIFY(inst->settings()->get(u"OverrideMemory"_s).toBool());

        // Resetting max-memory too turns off OverrideMemory
        const auto reset_max =
            InstanceOperations::resetInstanceSetting(*inst, u"max-memory");
        QVERIFY(reset_max.hasValue());
        QVERIFY(!reset_max.value().overridden);
        QCOMPARE(reset_max.value().value.toInt(), 4096);
        QVERIFY(!inst->settings()->get(u"OverrideMemory"_s).toBool());

        // Java path validation: reject nonexistent, directory, non-executable
        QVERIFY(!InstanceOperations::setInstanceSetting(
                     *inst, u"java-path",
                     FS::pathCombine(temp.path(), u"missing-java"_s))
                     .hasValue());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"java-path",
                                                        temp.path())
                     .hasValue());

        const QString non_exec = FS::pathCombine(temp.path(), u"plain.txt"_s);
        QVERIFY(FS::write(non_exec, "hello"));
#if defined(Q_OS_UNIX)
        QVERIFY(QFile::setPermissions(
            non_exec, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
#endif
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"java-path",
                                                        non_exec)
                     .hasValue());

#ifdef Q_OS_WIN
        const QString fake_java_name = u"fake-java.exe"_s;
#else
        const QString fake_java_name = u"fake-java"_s;
#endif
        const QString fake_java = FS::pathCombine(temp.path(), fake_java_name);
        QVERIFY(FS::write(fake_java, "#!/bin/sh\nexit 0\n"));
        QVERIFY(QFile::setPermissions(
            fake_java, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                           QFileDevice::ExeOwner));

        const auto set_java = InstanceOperations::setInstanceSetting(
            *inst, u"java-path", u"./"_s + fake_java_name, temp.path());
        QVERIFY(set_java.hasValue());
        QVERIFY(set_java.value().overridden);
        QVERIFY(inst->settings()->get(u"OverrideJavaLocation"_s).toBool());
        QCOMPARE(inst->javaPath(), QFileInfo(fake_java).absoluteFilePath());

        // JVM args & legacy OverrideJava migration
        const auto set_args = InstanceOperations::setInstanceSetting(
            *inst, u"jvm-args", u"-XX:+UseZGC"_s);
        QVERIFY(set_args.hasValue());
        QVERIFY(inst->settings()->get(u"OverrideJavaArgs"_s).toBool());
        QVERIFY(!InstanceOperations::setInstanceSetting(*inst, u"jvm-args",
                                                        u"-Dfoo=1\n-Dbar=2"_s)
                     .hasValue());

        // Simulate legacy OverrideJava=true and reset only java-path
        inst->settings()->set(u"OverrideJava"_s, true);
        inst->settings()->reset(u"OverrideJavaLocation"_s);
        inst->settings()->reset(u"OverrideJavaArgs"_s);
        const auto reset_java =
            InstanceOperations::resetInstanceSetting(*inst, u"java-path");
        QVERIFY(reset_java.hasValue());
        QVERIFY(!reset_java.value().overridden);
        QVERIFY(!inst->settings()->get(u"OverrideJava"_s).toBool());
        QVERIFY(!inst->settings()->get(u"OverrideJavaLocation"_s).toBool());
        QVERIFY(inst->settings()->get(u"OverrideJavaArgs"_s).toBool());
        QCOMPARE(inst->settings()->get(u"JvmArgs"_s).toString(),
                 u"-XX:+UseZGC"_s);

        // Stale inactive sibling keys must not resurrect when turning an
        // override gate from OFF to ON
        inst->settings()->set(u"PreLaunchCommand"_s, u"echo stale"_s);
        inst->settings()->set(u"OverrideCommands"_s, false);
        QVERIFY(InstanceOperations::setInstanceSetting(
                    *inst, u"wrapper-command", u"gamemoderun"_s)
                    .hasValue());
        QVERIFY(inst->settings()->get(u"OverrideCommands"_s).toBool());
        QCOMPARE(inst->getWrapperCommand(), u"gamemoderun"_s);
        QCOMPARE(inst->getPreLaunchCommand(), u""_s);

        // Pre/post/wrapper commands
        QVERIFY(InstanceOperations::setInstanceSetting(
                    *inst, u"pre-launch-command", u"echo pre"_s)
                    .hasValue());
        QVERIFY(InstanceOperations::setInstanceSetting(
                    *inst, u"wrapper-command", u"gamemoderun"_s)
                    .hasValue());
        QVERIFY(InstanceOperations::setInstanceSetting(
                    *inst, u"post-exit-command", u"echo post"_s)
                    .hasValue());
        QVERIFY(inst->settings()->get(u"OverrideCommands"_s).toBool());
        QCOMPARE(inst->getPreLaunchCommand(), u"echo pre"_s);
        QCOMPARE(inst->getWrapperCommand(), u"gamemoderun"_s);
        QCOMPARE(inst->getPostExitCommand(), u"echo post"_s);

        // Reset all settings clears every override gate
        const auto reset_all =
            InstanceOperations::resetAllInstanceSettings(*inst);
        QVERIFY(reset_all.hasValue());
        for (const auto& entry : reset_all.value())
        {
            QVERIFY(!entry.overridden);
        }
        QVERIFY(!inst->settings()->get(u"OverrideJavaLocation"_s).toBool());
        QVERIFY(!inst->settings()->get(u"OverrideJavaArgs"_s).toBool());
        QVERIFY(!inst->settings()->get(u"OverrideMemory"_s).toBool());
        QVERIFY(!inst->settings()->get(u"OverrideCommands"_s).toBool());

        // A4: GUI-written IgnoreJavaCompatibility/IgnoreJavaSecWarn and cached
        // Java metadata must not keep OverrideJavaLocation stuck true or wipe
        // global Java cache keys on set/reset.
        global->registerSetting(u"JavaTimestamp"_s, 0);
        global->registerSetting(u"JavaVersion"_s, QString());
        global->registerSetting(u"JavaArchitecture"_s, QString());
        global->registerSetting(u"JavaRealArchitecture"_s, QString());
        global->registerSetting(u"JavaVendor"_s, QString());
        global->registerSetting(u"IgnoreJavaCompatibility"_s, false);
        global->registerSetting(u"IgnoreJavaSecWarn"_s, false);
        global->set(u"JavaTimestamp"_s, 123456);
        global->set(u"JavaVersion"_s, u"21.0.5"_s);
        global->set(u"JavaArchitecture"_s, u"64"_s);
        global->set(u"JavaRealArchitecture"_s, u"amd64"_s);
        global->set(u"JavaVendor"_s, u"GlobalVendor"_s);

        // Reload instance so Java passthrough/override keys bind to global
        InstanceList list2(global, inst_dir);
        QCOMPARE(list2.loadList(), InstanceList::NoError);
        const auto inst2 = list2.getInstanceById(u"cfg-test"_s);
        QVERIFY(inst2 != nullptr);

        // Seed GUI-style Java override + cached instance Java metadata
        {
            const auto s = inst2->settings();
            SettingsObject::Lock lock(s);
            s->set(u"OverrideJavaLocation"_s, true);
            s->set(u"JavaPath"_s, fake_java);
            s->set(u"IgnoreJavaCompatibility"_s, false);
            s->set(u"IgnoreJavaSecWarn"_s, true);
            s->set(u"JavaTimestamp"_s, 999999);
            s->set(u"JavaVersion"_s, u"17.0.1"_s);
            s->set(u"JavaArchitecture"_s, u"64"_s);
            s->set(u"JavaRealArchitecture"_s, u"x86_64"_s);
            s->set(u"JavaVendor"_s, u"StaleVendor"_s);
            QVERIFY(lock.unlock());
        }

        // Changing java-path invalidates instance cached Java metadata without
        // touching global Java metadata
        const auto set_java2 = InstanceOperations::setInstanceSetting(
            *inst2, u"java-path", fake_java);
        QVERIFY(set_java2.hasValue());
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaTimestamp"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaVersion"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaArchitecture"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaRealArchitecture"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaVendor"_s));
        QCOMPARE(global->get(u"JavaTimestamp"_s).toInt(), 123456);
        QCOMPARE(global->get(u"JavaVersion"_s).toString(), u"21.0.5"_s);
        QCOMPARE(global->get(u"JavaVendor"_s).toString(), u"GlobalVendor"_s);

        // Resetting java-path clears IgnoreJavaCompatibility/IgnoreJavaSecWarn
        // and clears OverrideJavaLocation while keeping global cache intact
        {
            const auto s = inst2->settings();
            SettingsObject::Lock lock(s);
            s->set(u"JavaTimestamp"_s, 777777);
            s->set(u"JavaVersion"_s, u"17.0.2"_s);
            QVERIFY(lock.unlock());
        }
        const auto reset_java2 =
            InstanceOperations::resetInstanceSetting(*inst2, u"java-path");
        QVERIFY(reset_java2.hasValue());
        QVERIFY(!reset_java2.value().overridden);
        QVERIFY(!inst2->settings()->get(u"OverrideJavaLocation"_s).toBool());
        QVERIFY(
            !inst2->settings()->hasStoredValue(u"IgnoreJavaCompatibility"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"IgnoreJavaSecWarn"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaTimestamp"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaVersion"_s));
        QCOMPARE(global->get(u"JavaTimestamp"_s).toInt(), 123456);
        QCOMPARE(global->get(u"JavaVersion"_s).toString(), u"21.0.5"_s);

        // Resetting --all also clears GUI-written IgnoreJava* & OverrideJavaLocation
        {
            const auto s = inst2->settings();
            SettingsObject::Lock lock(s);
            s->set(u"OverrideJavaLocation"_s, true);
            s->set(u"JavaPath"_s, fake_java);
            s->set(u"IgnoreJavaCompatibility"_s, false);
            s->set(u"IgnoreJavaSecWarn"_s, false);
            s->set(u"JavaVendor"_s, u"OldVendor"_s);
            QVERIFY(lock.unlock());
        }
        QVERIFY(InstanceOperations::resetAllInstanceSettings(*inst2).hasValue());
        QVERIFY(!inst2->settings()->get(u"OverrideJavaLocation"_s).toBool());
        QVERIFY(
            !inst2->settings()->hasStoredValue(u"IgnoreJavaCompatibility"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"IgnoreJavaSecWarn"_s));
        QVERIFY(!inst2->settings()->hasStoredValue(u"JavaVendor"_s));
        QCOMPARE(global->get(u"JavaVendor"_s).toString(), u"GlobalVendor"_s);

        // Failed save reloads on-disk settings instead of leaving mutated state
#if defined(Q_OS_UNIX)
        if (::geteuid() != 0)
#endif
        {
            const QString cfg_path = FS::pathCombine(inst_dir, u"cfg-test"_s,
                                                     u"instance.cfg"_s);
            const ScopedReadOnlyFile ro_cfg(cfg_path);
            QVERIFY(ro_cfg.active);
            QVERIFY(!InstanceOperations::setInstanceSetting(
                         *inst2, u"jvm-args", u"-Xmx9G"_s)
                         .hasValue());
            QVERIFY(!inst2->settings()->get(u"OverrideJavaArgs"_s).toBool());
            QVERIFY(!inst2->settings()->hasStoredValue(u"JvmArgs"_s));
        }
    }

    void test_delete_and_trash_never_leave_instance_folder_with_symlinks()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString outside_dir = FS::pathCombine(temp.path(), u"outside"_s);
        const QString outside_file =
            FS::pathCombine(outside_dir, u"precious.txt"_s);
        const QString outside_subdir =
            FS::pathCombine(outside_dir, u"precious_dir"_s);
        const QString outside_subfile =
            FS::pathCombine(outside_subdir, u"keep.txt"_s);
        QVERIFY(FS::write(outside_file, "do-not-delete"));
        QVERIFY(FS::write(outside_subfile, "do-not-delete-dir"));

        const auto global = makeGlobalSettings(temp.path());

        // 1. Permanent delete of normal instance containing symlinks to outside
        QVERIFY(createManualInstance(inst_dir, u"del-with-links"_s,
                                     u"Del Links"_s, u"1.20.4"_s));
        const QString inst1_root =
            FS::pathCombine(inst_dir, u"del-with-links"_s);
#if defined(Q_OS_UNIX)
        QCOMPARE(::symlink(QFile::encodeName(outside_file).constData(),
                           QFile::encodeName(
                               FS::pathCombine(inst1_root, u"file-link"_s))
                               .constData()),
                 0);
        QCOMPARE(::symlink(QFile::encodeName(outside_subdir).constData(),
                           QFile::encodeName(
                               FS::pathCombine(inst1_root, u"dir-link"_s))
                               .constData()),
                 0);
        QCOMPARE(::symlink("/nonexistent/dangling/target",
                           QFile::encodeName(
                               FS::pathCombine(inst1_root, u"dangling-link"_s))
                               .constData()),
                 0);

        // 2. Permanent delete of an instance whose folder ITSELF is a symlink
        const QString external_inst =
            FS::pathCombine(outside_dir, u"linked-instance-target"_s);
        QVERIFY(createManualInstance(outside_dir, u"linked-instance-target"_s,
                                     u"External Inst"_s, u"1.20.4"_s));
        const QString external_marker =
            FS::pathCombine(external_inst, u"marker.txt"_s);
        QVERIFY(FS::write(external_marker, "external-intact"));
        const QString symlink_inst_path =
            FS::pathCombine(inst_dir, u"symlink-inst"_s);
        QCOMPARE(::symlink(QFile::encodeName(external_inst).constData(),
                           QFile::encodeName(symlink_inst_path).constData()),
                 0);
#endif

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        list.setInstanceGroup(u"del-with-links"_s, u"TempGroup"_s);

        // Unsafe IDs must be rejected immediately
        QVERIFY(!list.deleteInstance(u"../outside"_s));
        QVERIFY(!list.trashInstance(u"../outside"_s));
        QVERIFY(!list.deleteInstance(u"."_s));
        QVERIFY(!list.deleteInstance(u".."_s));

        // Permanent delete #1 (contains symlinks)
        QSignalSpy del_spy(&list, &InstanceList::deleteInstanceFinished);
        QVERIFY(list.deleteInstance(u"del-with-links"_s));
        QVERIFY(del_spy.wait(5000));
        QCOMPARE(del_spy.count(), 1);
        QCOMPARE(del_spy.at(0).at(0).toString(), u"del-with-links"_s);
        QCOMPARE(del_spy.at(0).at(1).toBool(), true);
        QVERIFY(!QFileInfo::exists(inst1_root));
        QVERIFY(!QFileInfo(inst1_root).isSymLink());
        QVERIFY(QFileInfo::exists(outside_file));
        QVERIFY(QFileInfo::exists(outside_subfile));
        QVERIFY(list.getInstanceGroup(u"del-with-links"_s).isEmpty());

#if defined(Q_OS_UNIX)
        // Permanent delete #2 (instance root itself is a symlink)
        del_spy.clear();
        QVERIFY(list.deleteInstance(u"symlink-inst"_s));
        QVERIFY(del_spy.wait(5000));
        QCOMPARE(del_spy.count(), 1);
        QCOMPARE(del_spy.at(0).at(0).toString(), u"symlink-inst"_s);
        QCOMPARE(del_spy.at(0).at(1).toBool(), true);
        QVERIFY(!QFileInfo::exists(symlink_inst_path));
        QVERIFY(!QFileInfo(symlink_inst_path).isSymLink());
        QVERIFY(QFileInfo::exists(external_inst));
        QVERIFY(QFileInfo::exists(external_marker));

#if !defined(Q_OS_MACOS)
        // 3. Trash tests using isolated XDG_DATA_HOME inside temp dir
        //    (macOS ignores XDG_DATA_HOME and moves items into ~/.Trash)
        const QString fake_xdg = FS::pathCombine(temp.path(), u"xdg-data"_s);
        QVERIFY(FS::ensureFolderPathExists(fake_xdg));
        const ScopedEnvVar xdg_guard("XDG_DATA_HOME", fake_xdg.toUtf8());

        QVERIFY(createManualInstance(inst_dir, u"trash-with-links"_s,
                                     u"Trash Links"_s, u"1.20.4"_s));
        const QString trash_inst_root =
            FS::pathCombine(inst_dir, u"trash-with-links"_s);
        QCOMPARE(::symlink(QFile::encodeName(outside_subdir).constData(),
                           QFile::encodeName(
                               FS::pathCombine(trash_inst_root, u"dir-link"_s))
                               .constData()),
                 0);

        const QString trash_sym_path =
            FS::pathCombine(inst_dir, u"trash-symlink-inst"_s);
        QCOMPARE(::symlink(QFile::encodeName(external_inst).constData(),
                           QFile::encodeName(trash_sym_path).constData()),
                 0);

        QCOMPARE(list.loadList(), InstanceList::NoError);
        QSignalSpy trash_spy(&list, &InstanceList::trashInstanceFinished);
        QVERIFY(list.trashInstance(u"trash-with-links"_s));
        QVERIFY(trash_spy.wait(5000));
        QCOMPARE(trash_spy.count(), 1);
        QCOMPARE(trash_spy.at(0).at(0).toString(), u"trash-with-links"_s);
        QCOMPARE(trash_spy.at(0).at(1).toBool(), true);
        const QString trashed_loc = trash_spy.at(0).at(2).toString();
        QVERIFY(!trashed_loc.isEmpty());
        QVERIFY(QFileInfo::exists(trashed_loc));
        QVERIFY(!QFileInfo::exists(trash_inst_root));
        QVERIFY(QFileInfo::exists(outside_subfile));

        trash_spy.clear();
        QVERIFY(list.trashInstance(u"trash-symlink-inst"_s));
        QVERIFY(trash_spy.wait(5000));
        QCOMPARE(trash_spy.count(), 1);
        QCOMPARE(trash_spy.at(0).at(0).toString(), u"trash-symlink-inst"_s);
        QCOMPARE(trash_spy.at(0).at(1).toBool(), true);
        QVERIFY(!QFileInfo::exists(trash_sym_path));
        QVERIFY(!QFileInfo(trash_sym_path).isSymLink());
        QVERIFY(QFileInfo::exists(external_inst));
        QVERIFY(QFileInfo::exists(external_marker));
#endif

        // 4. Special characters allowed in Linux/POSIX folder names (a:b, back\slash)
        QVERIFY(createManualInstance(inst_dir, u"a:b"_s, u"Colon Name"_s,
                                     u"1.20.4"_s));
        QVERIFY(createManualInstance(inst_dir, u"back\\slash"_s,
                                     u"Backslash Name"_s, u"1.20.4"_s));
        QCOMPARE(list.loadList(), InstanceList::NoError);
        QVERIFY(list.getInstanceById(u"a:b"_s) != nullptr);
        QVERIFY(list.getInstanceById(u"back\\slash"_s) != nullptr);

        del_spy.clear();
        QVERIFY(list.deleteInstance(u"a:b"_s));
        QVERIFY(del_spy.wait(5000));
        QCOMPARE(del_spy.count(), 1);
        QCOMPARE(del_spy.at(0).at(0).toString(), u"a:b"_s);
        QCOMPARE(del_spy.at(0).at(1).toBool(), true);
        QVERIFY(!QFileInfo::exists(FS::pathCombine(inst_dir, u"a:b"_s)));

#if !defined(Q_OS_MACOS)
        trash_spy.clear();
        QVERIFY(list.trashInstance(u"back\\slash"_s));
        QVERIFY(trash_spy.wait(5000));
        QCOMPARE(trash_spy.count(), 1);
        QCOMPARE(trash_spy.at(0).at(0).toString(), u"back\\slash"_s);
        QCOMPARE(trash_spy.at(0).at(1).toBool(), true);
#else
        del_spy.clear();
        QVERIFY(list.deleteInstance(u"back\\slash"_s));
        QVERIFY(del_spy.wait(5000));
        QCOMPARE(del_spy.count(), 1);
        QCOMPARE(del_spy.at(0).at(0).toString(), u"back\\slash"_s);
        QCOMPARE(del_spy.at(0).at(1).toBool(), true);
#endif
        QVERIFY(
            !QFileInfo::exists(FS::pathCombine(inst_dir, u"back\\slash"_s)));
#endif
    }

    void test_desktop_shortcut()
    {
        QCOMPARE(DesktopShortcut::quoteDesktopExecArg(u"plain"_s),
                 u"\"plain\""_s);
        QCOMPARE(DesktopShortcut::quoteDesktopExecArg(u"a\"b$c`d\\e%f\ng"_s),
                 u"\"a\\\\\"b\\\\$c\\\\`d\\\\\\\\e%%f g\""_s);
        QCOMPARE(
            DesktopShortcut::quoteDesktopExecArg(u"a\tb\x1b" u"c\x7f" u"d"_s),
            u"\"a b c d\""_s);
        QCOMPARE(DesktopShortcut::quoteDesktopExecArg(
                     u"x\u0085y\u2028z\u2029w"_s),
                 u"\"x y z w\""_s);

        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString desktop_dir = FS::pathCombine(temp.path(), u"Desktop"_s);
        QVERIFY(FS::ensureFolderPathExists(desktop_dir));
        const auto global = makeGlobalSettings(temp.path());

        QVERIFY(createManualInstance(inst_dir, u"my-inst"_s, u"My Instance"_s,
                                     u"1.20.4"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"my-inst"_s);
        QVERIFY(inst != nullptr);

        // Missing target directory fails
        DesktopShortcut::Options missing_opts;
        missing_opts.directory = FS::pathCombine(temp.path(), u"no-such-dir"_s);
        missing_opts.executable_path = u"/usr/bin/polymc"_s;
        QVERIFY(!DesktopShortcut::create(*inst, missing_opts).hasValue());

#if defined(Q_OS_WIN)
        DesktopShortcut::Options win_opts;
        win_opts.directory = desktop_dir;
        win_opts.executable_path = QCoreApplication::applicationFilePath();
        win_opts.data_dir = temp.path();
        const auto win_created = DesktopShortcut::create(*inst, win_opts);
        QVERIFY2(win_created.hasValue(),
                 win_created ? "" : qPrintable(win_created.error()));
        QVERIFY(QFileInfo::exists(win_created.value()));
        QVERIFY(win_created.value().endsWith(u".lnk"_s));

        // Overwriting an existing .lnk must succeed (isSymbolicLink excludes .lnk)
        const auto win_overwrite = DesktopShortcut::create(*inst, win_opts);
        QVERIFY2(win_overwrite.hasValue(),
                 win_overwrite ? "" : qPrintable(win_overwrite.error()));
        QCOMPARE(win_overwrite.value(), win_created.value());
#elif !defined(Q_OS_MACOS)
        DesktopShortcut::Options opts;
        opts.directory = desktop_dir;
        opts.executable_path = u"/opt/PolyMC/polymc"_s;
        opts.is_flatpak = false;

        const auto created = DesktopShortcut::create(*inst, opts);
        QVERIFY(created.hasValue());
        QCOMPARE(QFileInfo(created.value()).fileName(),
                 u"Launch my-inst.desktop"_s);

        const auto content = FS::read(created.value());
        QVERIFY(content.hasValue());
        const QString text = QString::fromUtf8(content.value());
        QVERIFY(text.contains("[Desktop Entry]\n"_L1));
        QVERIFY(text.contains("Name=My Instance\n"_L1));
        QVERIFY(text.contains(
            "Exec=\"/opt/PolyMC/polymc\" -l \"my-inst\" %U\n"_L1));
        QVERIFY(text.contains("Terminal=false\n"_L1));
        QVERIFY(QFileInfo(created.value()).permissions() &
                QFileDevice::ExeOwner);

        // Flatpak exec format
        opts.is_flatpak = true;
        const auto flatpak_created = DesktopShortcut::create(*inst, opts);
        QVERIFY(flatpak_created.hasValue());
        const auto flatpak_content = FS::read(flatpak_created.value());
        QVERIFY(flatpak_content.hasValue());
        QVERIFY(QString::fromUtf8(flatpak_content.value())
                    .contains("Exec=flatpak run org.polymc.PolyMC -l "
                              "\"my-inst\" %U\n"_L1));

        // Custom data directory (-d) is quoted and preserved
        opts.is_flatpak = false;
        opts.data_dir = u"/tmp/my data/$dir"_s;
        const auto custom_dir_created = DesktopShortcut::create(*inst, opts);
        QVERIFY(custom_dir_created.hasValue());
        const auto custom_dir_content = FS::read(custom_dir_created.value());
        QVERIFY(custom_dir_content.hasValue());
        QVERIFY(
            QString::fromUtf8(custom_dir_content.value())
                .contains("Exec=\"/opt/PolyMC/polymc\" -d \"/tmp/my "
                          "data/\\\\$dir\" -l \"my-inst\" %U\n"_L1));

        // Backslash, leading/trailing space, and C0/C1/Unicode control chars in
        // Name= are escaped/sanitized
        QVERIFY(inst->setName(u" Bad\\Name\tCtrl\x1b" u"End\u2028 "_s));
        const auto escaped_created = DesktopShortcut::create(*inst, opts);
        QVERIFY(escaped_created.hasValue());
        const auto escaped_content = FS::read(escaped_created.value());
        QVERIFY(escaped_content.hasValue());
        QVERIFY(QString::fromUtf8(escaped_content.value())
                    .contains("Name=\\sBad\\\\Name Ctrl End \\s\n"_L1));

        // Pre-existing symlink at .desktop path must be refused without
        // overwriting the target file
        const QString victim = FS::pathCombine(temp.path(), u"victim.txt"_s);
        QVERIFY(FS::write(victim, "keep-me").hasValue());
        QVERIFY(QFile::remove(escaped_created.value()));
        QCOMPARE(::symlink(QFile::encodeName(victim).constData(),
                           QFile::encodeName(escaped_created.value())
                               .constData()),
                 0);
        const auto sym_res = DesktopShortcut::create(*inst, opts);
        QVERIFY(!sym_res.hasValue());
        QCOMPARE(FS::read(victim).value(), QByteArray("keep-me"));

        // Pre-existing FIFO at .desktop path must be refused immediately without
        // blocking
        QVERIFY(QFile::remove(escaped_created.value()));
        QCOMPARE(::mkfifo(QFile::encodeName(escaped_created.value()).constData(),
                          0600),
                 0);
        const auto fifo_res = DesktopShortcut::create(*inst, opts);
        QVERIFY(!fifo_res.hasValue());
        QVERIFY(QFile::remove(escaped_created.value()));
#endif
    }

    void test_component_add_refuses_leftover_patch_files()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());

        QVERIFY(createManualInstance(inst_dir, u"orphan"_s, u"Orphan"_s,
                                     u"1.20.4"_s));
        const QString inst_root = FS::pathCombine(inst_dir, u"orphan"_s);
        const QString fabric_patch = FS::pathCombine(
            inst_root, u"patches"_s, u"net.fabricmc.fabric-loader.json"_s);
        const QString custom_patch =
            FS::pathCombine(inst_root, u"patches"_s, u"my.patch.json"_s);
        const QByteArray fabric_body =
            R"({"formatVersion":1,"name":"My Fabric","uid":"net.fabricmc.fabric-loader","version":"0.1-mine"})";
        const QByteArray custom_body =
            R"({"formatVersion":1,"name":"Custom User Patch","uid":"my.patch","version":"42"})";
        QVERIFY(FS::write(fabric_patch, fabric_body).hasValue());
        QVERIFY(FS::write(custom_patch, custom_body).hasValue());

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"orphan"_s);
        QVERIFY(inst != nullptr);

        // 1. Pre-check and component-add must refuse when leftover patch exists
        const auto precheck = InstanceOperations::validateComponentChange(
            *inst, u"fabric", u"0.16.0"_s, false);
        QVERIFY(!precheck.hasValue());
        QCOMPARE(precheck.error().kind,
                 InstanceOperations::ErrorKind::AlreadyExists);
        QVERIFY(precheck.error().message.contains(fabric_patch));

        const auto added =
            InstanceOperations::addComponent(*inst, u"fabric", u"0.16.0"_s);
        QVERIFY(!added.hasValue());
        QCOMPARE(added.error().kind,
                 InstanceOperations::ErrorKind::AlreadyExists);
        QVERIFY(added.error().message.contains(fabric_patch));
        QCOMPARE(FS::read(fabric_patch).value(), fabric_body);

        // 2. component-add --empty must refuse without overwriting or deleting patch
        const auto added_empty = InstanceOperations::addEmptyComponent(
            *inst, u"my.patch", u"Overwrite"_s);
        QVERIFY(!added_empty.hasValue());
        QCOMPARE(added_empty.error().kind,
                 InstanceOperations::ErrorKind::AlreadyExists);
        QVERIFY(added_empty.error().message.contains(custom_patch));
        QCOMPARE(FS::read(custom_patch).value(), custom_body);
    }

    void test_failed_save_preserves_in_memory_state_and_signals()
    {
#if defined(Q_OS_UNIX)
        if (::geteuid() == 0)
        {
            QSKIP("Root bypasses read-only file permission checks.");
        }
#endif
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());

        QVERIFY(createManualInstance(inst_dir, u"gui-inst"_s, u"Original"_s,
                                     u"1.20.4"_s));
        const QString cfg_path =
            FS::pathCombine(inst_dir, u"gui-inst"_s, u"instance.cfg"_s);
        const QString groups_path =
            FS::pathCombine(inst_dir, u"instgroups.json"_s);
        QVERIFY(
            FS::write(groups_path, R"({"formatVersion":"1","groups":{}})")
                .hasValue());

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"gui-inst"_s);
        QVERIFY(inst != nullptr);

        const ScopedReadOnlyFile ro_cfg(cfg_path);
        const ScopedReadOnlyFile ro_groups(groups_path);
        QVERIFY(ro_cfg.active);
        QVERIFY(ro_groups.active);

        auto settings = inst->settings();
        QSignalSpy changed_spy(settings.get(), &SettingsObject::settingChanged);
        QSignalSpy reset_spy(settings.get(), &SettingsObject::settingReset);
        QSignalSpy props_spy(inst.get(), &MinecraftInstance::propertiesChanged);
        QSignalSpy data_spy(&list, &QAbstractItemModel::dataChanged);

        // Single setting write: returns false, keeps value in memory, emits signal
        QVERIFY(!settings->set(u"notes"_s, u"Unsaved Notes"_s));
        QCOMPARE(settings->get(u"notes"_s).toString(), u"Unsaved Notes"_s);
        QCOMPARE(changed_spy.count(), 1);

        // Single setting reset: returns false, clears in memory, emits signal
        QVERIFY(!settings->reset(u"notes"_s));
        QCOMPARE(settings->get(u"notes"_s).toString(), QString());
        QCOMPARE(reset_spy.count(), 1);

        // Suspended batch save: unlock returns false, value stays in memory
        {
            SettingsObject::Lock lock(settings);
            QVERIFY(settings->set(u"notes"_s, u"Batched Notes"_s));
            QVERIFY(!lock.unlock());
        }
        QCOMPARE(settings->get(u"notes"_s).toString(), u"Batched Notes"_s);

        // MinecraftInstance setters keep in-memory state and emit propertiesChanged
        QVERIFY(!inst->setName(u"InMem Name"_s));
        QCOMPARE(inst->name(), u"InMem Name"_s);
        QVERIFY(!inst->setIconKey(u"grass"_s));
        QCOMPARE(inst->iconKey(), u"grass"_s);
        QCOMPARE(props_spy.count(), 2);

        // InstanceList group change keeps in-memory group and emits dataChanged
        data_spy.clear();
        QVERIFY(!list.setInstanceGroup(u"gui-inst"_s, u"Unsaved Group"_s));
        QCOMPARE(list.getInstanceGroup(u"gui-inst"_s), u"Unsaved Group"_s);
        QCOMPARE(data_spy.count(), 1);

        // On-disk state was not modified
        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        QCOMPARE(reloaded.getInstanceById(u"gui-inst"_s)->name(),
                 u"Original"_s);
        QCOMPARE(reloaded.getInstanceGroup(u"gui-inst"_s), QString());
    }

    void test_vanilla_creation_fails_before_commit_on_unwritable_staging()
    {
#if defined(Q_OS_UNIX)
        if (::geteuid() == 0)
        {
            QSKIP("Root bypasses directory permission checks.");
        }
#endif
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(inst_dir));
        const auto global = makeGlobalSettings(temp.path());
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        for (const QString& blocked_file :
             {u"instance.cfg"_s, u"mmc-pack.json"_s})
        {
            const QString staging_dir =
                FS::pathCombine(inst_dir, u".LAUNCHER_TEMP"_s,
                                u"ro-stage-"_s + blocked_file);
            QVERIFY(FS::ensureFolderPathExists(staging_dir));

            auto mc_ver = std::make_shared<Meta::Version>(u"net.minecraft"_s,
                                                          u"1.20.4"_s);
            auto* task = new VanillaCreationTask(mc_ver);
            task->setName(u"Two"_s);
            task->setIcon(u"default"_s);
            task->setStagingPath(staging_dir);
            task->setParentSettings(global);

            const QString ro_file = FS::pathCombine(staging_dir, blocked_file);
            QVERIFY(FS::write(ro_file, "").hasValue());
            const ScopedReadOnlyFile ro_guard(ro_file);
            QVERIFY(ro_guard.active);

            InstanceStaging staging(&list, task, staging_dir,
                                    InstanceName(u"Two"_s, u"1.20.4"_s), {});
            QSignalSpy finished_spy(&staging, &Task::finished);
            staging.start();
            QVERIFY(finished_spy.count() == 1 || finished_spy.wait(5000));

            QVERIFY(!staging.wasSuccessful());
            QVERIFY(!QFileInfo::exists(FS::pathCombine(inst_dir, u"Two"_s)));
        }
    }

    void test_legacy_neoforge_uid_handling()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());

        QVERIFY(createManualInstance(inst_dir, u"old-neo"_s, u"Old Neo"_s,
                                     u"1.20.1"_s, u"net.neoforged"_s,
                                     u"47.1.105"_s));
        QVERIFY(createManualInstance(inst_dir, u"new-neo"_s, u"New Neo"_s,
                                     u"1.21.1"_s, u"net.neoforged.neoforge"_s,
                                     u"21.1.0"_s));
        QVERIFY(createManualInstance(inst_dir, u"vanilla"_s, u"Vanilla"_s,
                                     u"1.21.1"_s));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto old_neo = list.getInstanceById(u"old-neo"_s);
        const auto new_neo = list.getInstanceById(u"new-neo"_s);
        const auto vanilla = list.getInstanceById(u"vanilla"_s);
        QVERIFY(old_neo != nullptr);
        QVERIFY(new_neo != nullptr);
        QVERIFY(vanilla != nullptr);

        // Adding net.neoforged on an instance without NeoForge resolves to the new UID
        const auto add_pre = InstanceOperations::validateComponentChange(
            *vanilla, u"net.neoforged", u"21.1.1"_s, false);
        QVERIFY(add_pre.hasValue());
        QCOMPARE(add_pre.value(), u"net.neoforged.neoforge"_s);

        const auto added = InstanceOperations::addComponent(
            *vanilla, u"net.neoforged", u"21.1.1"_s);
        QVERIFY(added.hasValue());
        QCOMPARE(added.value(), u"net.neoforged.neoforge"_s);

        // Refuse adding NeoForge while either NeoForge UID is installed
        for (const QString& req :
             {u"neoforge"_s, u"net.neoforged.neoforge"_s, u"net.neoforged"_s})
        {
            const auto add_old = InstanceOperations::validateComponentChange(
                *old_neo, req, u"47.1.106"_s, false);
            QVERIFY(!add_old.hasValue());
            QCOMPARE(add_old.error().kind,
                     InstanceOperations::ErrorKind::AlreadyExists);

            const auto add_new = InstanceOperations::validateComponentChange(
                *new_neo, req, u"21.1.1"_s, false);
            QVERIFY(!add_new.hasValue());
            QCOMPARE(add_new.error().kind,
                     InstanceOperations::ErrorKind::AlreadyExists);
        }

        // Changing version of old net.neoforged is refused (remove it and add neoforge)
        for (const QString& req : {u"net.neoforged"_s, u"neoforge"_s})
        {
            const auto pre_old = InstanceOperations::validateComponentChange(
                *old_neo, req, u"21.1.1"_s, true);
            QVERIFY(!pre_old.hasValue());
            QCOMPARE(pre_old.error().kind,
                     InstanceOperations::ErrorKind::InvalidInput);
            QVERIFY(pre_old.error().message.contains(
                "remove it and add neoforge"_L1));

            const auto set_old = InstanceOperations::setComponentVersion(
                *old_neo, req, u"21.1.1"_s);
            QVERIFY(!set_old.hasValue());
            QCOMPARE(set_old.error().kind,
                     InstanceOperations::ErrorKind::InvalidInput);
            QVERIFY(set_old.error().message.contains(
                "remove it and add neoforge"_L1));
        }

        // Removing old net.neoforged works by exact UID
        const auto removed =
            InstanceOperations::removeComponent(*old_neo, u"net.neoforged");
        QVERIFY(removed.hasValue());
        QCOMPARE(removed.value(), u"net.neoforged"_s);
        QCOMPARE(InstanceOperations::listComponents(*old_neo).value().size(),
                 1);
    }

    void test_failed_component_remove_keeps_patch_and_jarmod()
    {
#if defined(Q_OS_UNIX)
        if (::geteuid() == 0)
        {
            QSKIP("Root bypasses read-only file permission checks.");
        }
#endif
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"rm-ro"_s, u"RM RO"_s,
                                     u"1.20.4"_s));

        const QString inst_root = FS::pathCombine(inst_dir, u"rm-ro"_s);
        const QString jar_path =
            FS::pathCombine(inst_root, u"jarmods"_s, u"demo.jar"_s);
        const QByteArray jar_bytes = "fake-jar-bytes";
        QVERIFY(FS::write(jar_path, jar_bytes));

        const QString jarmod_patch = FS::pathCombine(
            inst_root, u"patches"_s, u"org.multimc.jarmod.demo.json"_s);
        const QByteArray jarmod_patch_bytes = R"({
            "formatVersion": 1,
            "name": "Demo Jarmod",
            "uid": "org.multimc.jarmod.demo",
            "jarMods": [
                {
                    "MMC-displayname": "demo",
                    "MMC-filename": "demo.jar",
                    "MMC-hint": "local",
                    "name": "org.multimc.jarmods:demo:1"
                }
            ]
        })";
        QVERIFY(FS::write(jarmod_patch, jarmod_patch_bytes));

        const QString custom_patch = FS::pathCombine(
            inst_root, u"patches"_s, u"org.example.patchonly.json"_s);
        const QByteArray custom_patch_bytes =
            R"({"formatVersion":1,"name":"Only Patch","uid":"org.example.patchonly","version":"1"})";
        QVERIFY(FS::write(custom_patch, custom_patch_bytes));

        const QString pack_path =
            FS::pathCombine(inst_root, u"mmc-pack.json"_s);
        const QByteArray pack_json = R"({
            "formatVersion": 1,
            "components": [
                {"uid": "net.minecraft", "version": "1.20.4", "important": true},
                {"uid": "org.multimc.jarmod.demo", "cachedName": "Demo Jarmod"},
                {"uid": "org.example.patchonly", "cachedName": "Only Patch", "cachedVersion": "1"}
            ]
        })";
        QVERIFY(FS::write(pack_path, pack_json));

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto inst = list.getInstanceById(u"rm-ro"_s);
        QVERIFY(inst != nullptr);
        auto* profile = inst->getPackProfile();
        QVERIFY(profile != nullptr);
        QVERIFY(profile->ensureLoaded());

        {
            const ScopedReadOnlyFile ro_pack(pack_path);
            QVERIFY(ro_pack.active);

            // GUI removal path: PackProfile::remove(row) must fail without deleting files
            QVERIFY(!profile->remove(1));
            QVERIFY(profile->getComponent(u"org.multimc.jarmod.demo"_s) !=
                    nullptr);
            QVERIFY(QFileInfo::exists(jarmod_patch));
            QCOMPARE(FS::read(jarmod_patch).value(), jarmod_patch_bytes);
            QVERIFY(QFileInfo::exists(jar_path));
            QCOMPARE(FS::read(jar_path).value(), jar_bytes);

            // CLI removal path: InstanceOperations::removeComponent must fail without deleting files
            const auto rm_res = InstanceOperations::removeComponent(
                *inst, u"org.example.patchonly");
            QVERIFY(!rm_res.hasValue());
            QCOMPARE(rm_res.error().kind,
                     InstanceOperations::ErrorKind::Failed);
            QVERIFY(profile->getComponent(u"org.example.patchonly"_s) !=
                    nullptr);
            QVERIFY(QFileInfo::exists(custom_patch));
            QCOMPARE(FS::read(custom_patch).value(), custom_patch_bytes);
        }

        // Once writable again, removal saves mmc-pack.json and deletes both files
        QVERIFY(profile->remove(1));
        QVERIFY(profile->getComponent(u"org.multimc.jarmod.demo"_s) == nullptr);
        QVERIFY(!QFileInfo::exists(jarmod_patch));
        QVERIFY(!QFileInfo::exists(jar_path));
    }

    void test_copy_instance_detaches_symlinked_instance_cfg()
    {
#if !defined(Q_OS_UNIX)
        QSKIP("Symlink instance.cfg test requires Unix symlinks.");
#else
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const QString outside_cfg =
            FS::pathCombine(temp.path(), u"outside"_s, u"shared.cfg"_s);
        const QByteArray outside_cfg_bytes =
            "InstanceType=OneSix\nname=Original Name\niconKey=default\n"
            "notes=Keep these notes\n";
        QVERIFY(FS::write(outside_cfg, outside_cfg_bytes));

        const QString src_root = FS::pathCombine(inst_dir, u"sym-src"_s);
        QVERIFY(FS::ensureFolderPathExists(src_root));
        const QString src_cfg = FS::pathCombine(src_root, u"instance.cfg"_s);
        QCOMPARE(::symlink(QFile::encodeName(outside_cfg).constData(),
                           QFile::encodeName(src_cfg).constData()),
                 0);
        QVERIFY(FS::write(
            FS::pathCombine(src_root, u"mmc-pack.json"_s),
            R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true}]})"));

        const auto global = makeGlobalSettings(temp.path());
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto src = list.getInstanceById(u"sym-src"_s);
        QVERIFY(src != nullptr);
        QCOMPARE(src->name(), u"Original Name"_s);

        auto* copy_task = new InstanceCopyTask(src, true, false);
        copy_task->setName(u"Copied Name"_s);
        copy_task->setIcon(u"default"_s);
        unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(copy_task));
        auto* staging = qobject_cast<InstanceStaging*>(wrapped.get());
        QVERIFY(staging != nullptr);
        QVERIFY(runTaskAndWait(wrapped.get()));

        const QString copy_id = staging->committedInstanceId();
        const auto copied = list.getInstanceById(copy_id);
        QVERIFY(copied != nullptr);
        QCOMPARE(copied->name(), u"Copied Name"_s);
        QCOMPARE(copied->notes(), u"Keep these notes"_s);
        const QString copy_cfg =
            FS::pathCombine(copied->instanceRoot(), u"instance.cfg"_s);
        QVERIFY(!QFileInfo(copy_cfg).isSymLink());

        // Original external config and original instance must be untouched
        QCOMPARE(FS::read(outside_cfg).value(), outside_cfg_bytes);
        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        QCOMPARE(reloaded.getInstanceById(u"sym-src"_s)->name(),
                 u"Original Name"_s);
        QCOMPARE(reloaded.getInstanceById(copy_id)->name(), u"Copied Name"_s);
#endif
    }

    void test_commit_clears_stale_group_for_reused_instance_id()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(inst_dir));
        const QString groups_path =
            FS::pathCombine(inst_dir, u"instgroups.json"_s);
        QVERIFY(FS::write(
            groups_path,
            R"({"formatVersion":"1","groups":{"First":{"hidden":false,"instances":["Reused"]}}})"));

        const auto global = makeGlobalSettings(temp.path());
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        auto mc_ver = std::make_shared<Meta::Version>(u"net.minecraft"_s,
                                                      u"1.20.4"_s);
        auto* create_task = new VanillaCreationTask(mc_ver);
        create_task->setName(u"Reused"_s);
        create_task->setIcon(u"default"_s);

        unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(create_task));
        auto* staging = qobject_cast<InstanceStaging*>(wrapped.get());
        QVERIFY(staging != nullptr);
        QVERIFY(runTaskAndWait(wrapped.get()));

        const QString created_id = staging->committedInstanceId();
        QCOMPARE(created_id, u"Reused"_s);
        QVERIFY(list.getInstanceGroup(created_id).isEmpty());

        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        QVERIFY(reloaded.getInstanceGroup(created_id).isEmpty());
    }

    void test_cancel_and_destroy_staging_joins_copy_and_prevents_commit()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"cancel-src"_s,
                                     u"Cancel Src"_s, u"1.20.4"_s));
        const QString src_root = FS::pathCombine(inst_dir, u"cancel-src"_s);
        for (int i = 0; i < 32; ++i)
        {
            QVERIFY(FS::write(
                FS::pathCombine(src_root, u".minecraft/data"_s,
                                u"chunk-%1.bin"_s.arg(i)),
                QByteArray(16 * 1024, 'x')));
        }

        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        const auto src = list.getInstanceById(u"cancel-src"_s);
        QVERIFY(src != nullptr);

        auto* copy_task = new InstanceCopyTask(src, true, false);
        copy_task->setName(u"Should Never Commit"_s);
        copy_task->setIcon(u"default"_s);
        unique_qobject_ptr<Task> wrapped(list.wrapInstanceTask(copy_task));
        auto* staging = qobject_cast<InstanceStaging*>(wrapped.get());
        QVERIFY(staging != nullptr);

        staging->start();
        staging->cancelAndDestroyStaging();
        wrapped.reset();
        QCoreApplication::processEvents();

        QCOMPARE(list.count(), 1);
        QVERIFY(list.getInstanceById(u"Should Never Commit"_s) == nullptr);
        QVERIFY(
            !QFileInfo::exists(FS::pathCombine(inst_dir, u"Should Never Commit"_s)));
        const QDir temp_root(FS::pathCombine(inst_dir, u".LAUNCHER_TEMP"_s));
        QVERIFY(temp_root.entryList(QDir::NoDotAndDotDot | QDir::AllEntries)
                    .isEmpty());
    }

    void test_component_rollback_revert_and_uid_hardening()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        const auto global = makeGlobalSettings(temp.path());
        QVERIFY(createManualInstance(inst_dir, u"comp-hard"_s,
                                     u"Comp Hard"_s, u"1.20.4"_s));
        const QString inst_root = FS::pathCombine(inst_dir, u"comp-hard"_s);
        const QString pack_path =
            FS::pathCombine(inst_root, u"mmc-pack.json"_s);

        // 1. addEmptyComponent rejects Windows-invalid chars (<>"|?*) and
        //    reserved aliases (fabric, forge, minecraft, mc)
        {
            InstanceList list(global, inst_dir);
            QCOMPARE(list.loadList(), InstanceList::NoError);
            const auto inst = list.getInstanceById(u"comp-hard"_s);
            QVERIFY(inst != nullptr);
            for (const QString& bad_uid :
                 {u"org.bad*uid"_s, u"org.bad?uid"_s, u"org.bad<uid"_s,
                  u"org.bad>uid"_s, u"org.bad\"uid"_s, u"org.bad|uid"_s,
                  u"org.bad#uid"_s, u"org.bad\x7f" u"uid"_s, u"foo."_s,
                  u"net.minecraft."_s, u"CON"_s, u"NUL.txt"_s, u"COM1"_s,
                  u"fabric"_s, u"Forge"_s, u"minecraft"_s, u"mc"_s})
            {
                const auto res = InstanceOperations::addEmptyComponent(
                    *inst, bad_uid, u"Bad"_s);
                QVERIFY(!res.hasValue());
                QCOMPARE(res.error().kind,
                         InstanceOperations::ErrorKind::InvalidInput);
            }
            // Case-insensitive collision with installed net.minecraft refused
            const auto ci_empty = InstanceOperations::addEmptyComponent(
                *inst, u"NET.MINECRAFT"_s, u"Dup"_s);
            QVERIFY(!ci_empty.hasValue());
            QCOMPARE(ci_empty.error().kind,
                     InstanceOperations::ErrorKind::AlreadyExists);
            const auto ci_add = InstanceOperations::validateComponentChange(
                *inst, u"NET.MINECRAFT"_s, u"1.20.4"_s, false);
            QVERIFY(!ci_add.hasValue());
            QCOMPARE(ci_add.error().kind,
                     InstanceOperations::ErrorKind::AlreadyExists);
            const auto dot_add = InstanceOperations::validateComponentChange(
                *inst, u"net.minecraft."_s, u"1.20.4"_s, false);
            QVERIFY(!dot_add.hasValue());
            QCOMPARE(dot_add.error().kind,
                     InstanceOperations::ErrorKind::InvalidInput);
        }

        // 2. Component::revert() clears stale custom cached metadata AND resets
        //    m_cachedVersion back to base m_version
        {
            const QString custom_patch = FS::pathCombine(
                inst_root, u"patches"_s, u"net.minecraft.json"_s);
            QVERIFY(FS::write(
                custom_patch,
                R"({"formatVersion":1,"name":"Custom Name","uid":"net.minecraft","version":"1.20.4-custom"})"));
            QVERIFY(FS::write(
                pack_path,
                R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true,"cachedVersion":"1.20.4-custom","cachedName":"Stale Custom Name","cachedVolatile":true,"cachedRequires":[{"uid":"org.stale","equals":"1"}],"cachedConflicts":[{"uid":"org.bad"}]}]})"));

            InstanceList list(global, inst_dir);
            QCOMPARE(list.loadList(), InstanceList::NoError);
            const auto inst = list.getInstanceById(u"comp-hard"_s);
            QVERIFY(inst != nullptr);
            auto* profile = inst->getPackProfile();
            QVERIFY(profile != nullptr);
            QVERIFY(profile->ensureLoaded());
            Component* mc = profile->getComponent(u"net.minecraft"_s);
            QVERIFY(mc != nullptr);
            QVERIFY(mc->isCustom());
            QVERIFY(mc->revert());
            QVERIFY(!mc->isCustom());
            QCOMPARE(mc->m_cachedVersion, u"1.20.4"_s);
            QCOMPARE(mc->getVersion(), u"1.20.4"_s);
            QVERIFY(mc->m_cachedName.isEmpty());
            QVERIFY(mc->m_cachedRequires.empty());
            QVERIFY(mc->m_cachedConflicts.empty());
            QVERIFY(!mc->m_cachedVolatile);
        }

        // 3. A3: failed saveNow() rolls back PackProfile so ~PackProfile() does
        //    not later overwrite mmc-pack.json with uncommitted mutations
#if defined(Q_OS_UNIX)
        if (::geteuid() == 0)
        {
            return;
        }
#endif
        {
            QVERIFY(FS::write(
                pack_path,
                R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true}]})"));
            {
                InstanceList list(global, inst_dir);
                QCOMPARE(list.loadList(), InstanceList::NoError);
                const auto inst = list.getInstanceById(u"comp-hard"_s);
                QVERIFY(inst != nullptr);
                {
                    const ScopedReadOnlyFile ro_pack(pack_path);
                    QVERIFY(ro_pack.active);
                    QVERIFY(!InstanceOperations::addEmptyComponent(
                                 *inst, u"org.example.fail"_s, u"Fail"_s)
                                 .hasValue());
                    QVERIFY(!InstanceOperations::setComponentVersion(
                                 *inst, u"minecraft"_s, u"1.21.1"_s)
                                 .hasValue());
                }
                // ScopedReadOnlyFile released here; ~InstanceList / ~PackProfile
                // now runs while mmc-pack.json is writable again!
                const auto comps = InstanceOperations::listComponents(*inst);
                QVERIFY(comps.hasValue());
                QCOMPARE(comps.value().size(), 1);
                QCOMPARE(comps.value().first().version, u"1.20.4"_s);
            }
            InstanceList reloaded(global, inst_dir);
            QCOMPARE(reloaded.loadList(), InstanceList::NoError);
            const auto reloaded_inst = reloaded.getInstanceById(u"comp-hard"_s);
            QVERIFY(reloaded_inst != nullptr);
            const auto comps =
                InstanceOperations::listComponents(*reloaded_inst);
            QVERIFY(comps.hasValue());
            QCOMPARE(comps.value().size(), 1);
            QCOMPARE(comps.value().first().uid, u"net.minecraft"_s);
            QCOMPARE(comps.value().first().version, u"1.20.4"_s);
        }
    }
};

QTEST_GUILESS_MAIN(InstanceOperationsTest)

#include "InstanceOperations_test.moc"
