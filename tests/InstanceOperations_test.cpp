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
        QCOMPARE(DesktopShortcut::quoteDesktopExecArg(u"a\tb\x1b" "c\x7f" "d"_s),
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
        QVERIFY(inst->setName(u" Bad\\Name\tCtrl\x1b" "End\u2028 "_s));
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

            // Patch-only component removal must also fail without deleting patch
            QVERIFY(!profile->remove(2));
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
};

QTEST_GUILESS_MAIN(InstanceOperationsTest)

#include "InstanceOperations_test.moc"
