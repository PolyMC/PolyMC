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

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QMimeData>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QSortFilterProxyModel>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#ifndef Q_OS_WIN
#include <unistd.h>
#endif

#include <FileSystem.h>

#include <minecraft/mod/MetadataHandler.h>
#include <minecraft/mod/Mod.h>
#include <minecraft/mod/Resource.h>
#include <minecraft/mod/ResourceFolderModel.h>

using namespace Qt::StringLiterals;

namespace
{
bool waitForUpdate(QSignalSpy& spy)
{
    return !spy.isEmpty() || spy.wait(4000);
}

void verifyTestFolder(QString path)
{
    QDir target_dir(FS::pathCombine(path, u"test_folder"_s));
    QVERIFY(target_dir.entryList().contains(u"pack.mcmeta"_s));
    QVERIFY(target_dir.entryList().contains(u"assets"_s));
}
}  // namespace

class ResourceFolderModelTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // test for GH-1178 - install a folder with files to a mod list
    void test_1178()
    {
        // source
        QString source =
            QFINDTESTDATA("testdata/ResourcePackParse/test_folder");

        // sanity check
        QVERIFY(!source.isEmpty());
        QVERIFY(!source.endsWith(u'/'));

        // 1. test with no trailing /
        {
            QString folder = source;
            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());

            ResourceFolderModel m(tempDir.path(),
                                  ResourceFolderModel::Kind::Mod, true);
            QSignalSpy spy(&m, &ResourceFolderModel::updateFinished);

            QVERIFY(m.installResource(folder));
            QVERIFY2(waitForUpdate(spy),
                     "Timer has expired. The update never finished.");

            verifyTestFolder(tempDir.path());
        }

        // 2. test with trailing /
        {
            QString folder = source + u'/';
            QTemporaryDir tempDir;
            QVERIFY(tempDir.isValid());

            ResourceFolderModel m(tempDir.path(),
                                  ResourceFolderModel::Kind::Mod, true);
            QSignalSpy spy(&m, &ResourceFolderModel::updateFinished);

            QVERIFY(m.installResource(folder));
            QVERIFY2(waitForUpdate(spy),
                     "Timer has expired. The update never finished.");

            verifyTestFolder(tempDir.path());
        }
    }

    void test_addFromWatch()
    {
        QString source = QFINDTESTDATA("testdata/ResourcePackParse");
        QVERIFY(!source.isEmpty());

        ResourceFolderModel model(source, ResourceFolderModel::Kind::Mod);

        QCOMPARE(model.size(), 0);

        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.startWatching());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        for (auto mod : model.allMods())
        {
            qDebug() << mod->name();
        }

        QCOMPARE(model.size(), 4);

        model.stopWatching();
    }

    void test_removeResource()
    {
        QString folder_resource =
            QFINDTESTDATA("testdata/ResourcePackParse/test_folder");
        QString file_mod =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!folder_resource.isEmpty());
        QVERIFY(!file_mod.isEmpty());

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        ResourceFolderModel model(QDir(tmp.path()));

        QCOMPARE(model.size(), 0);

        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);

        QVERIFY(model.installResource(file_mod));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QCOMPARE(model.size(), 1);
        qDebug() << "Added first mod.";

        spy.clear();
        QVERIFY(model.startWatching());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QCOMPARE(model.size(), 1);
        qDebug() << "Started watching the temp folder.";

        spy.clear();
        QVERIFY(model.installResource(folder_resource));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QCOMPARE(model.size(), 2);
        qDebug() << "Added second mod.";

        spy.clear();
        QVERIFY(model.uninstallResource(u"supercoolmod.jar"_s));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QCOMPARE(model.size(), 1);
        qDebug() << "Removed first mod.";

        QString mod_file_name{model.at(0)->fileinfo().fileName()};
        QVERIFY(!mod_file_name.isEmpty());

        spy.clear();
        QVERIFY(model.uninstallResource(mod_file_name));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QCOMPARE(model.size(), 0);
        qDebug() << "Removed second mod.";

        model.stopWatching();
    }

    void test_enable_disable()
    {
        QString folder_resource =
            QFINDTESTDATA("testdata/ResourcePackParse/test_folder");
        QString file_mod =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!folder_resource.isEmpty());
        QVERIFY(!file_mod.isEmpty());

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        ResourceFolderModel model(tmp.path());

        QCOMPARE(model.size(), 0);

        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);

        QVERIFY(model.installResource(folder_resource));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        spy.clear();
        QVERIFY(model.installResource(file_mod));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        for (const auto& res : model.all())
        {
            qDebug() << res->name();
        }

        QCOMPARE(model.size(), 2);

        auto* res_1 = model.at(0)->type() != ResourceType::FOLDER ? model.at(0)
                                                                  : model.at(1);
        auto* res_2 = model.at(0)->type() == ResourceType::FOLDER ? model.at(0)
                                                                  : model.at(1);
        auto id_1 = res_1->internal_id();
        auto id_2 = res_2->internal_id();
        bool initial_enabled_res_2 = res_2->enabled();
        bool initial_enabled_res_1 = res_1->enabled();

        QVERIFY(res_1->type() != ResourceType::FOLDER &&
                res_1->type() != ResourceType::UNKNOWN);
        qDebug() << "res_1 is of the correct type.";
        QVERIFY(res_1->enabled());
        qDebug() << "res_1 is initially enabled.";

        QVERIFY(res_1->enable(EnableAction::TOGGLE));

        QVERIFY(res_1->enabled() == !initial_enabled_res_1);
        qDebug() << "res_1 got successfully toggled.";

        QVERIFY(res_1->enable(EnableAction::TOGGLE));
        qDebug() << "res_1 got successfully toggled again.";

        QVERIFY(res_1->enabled() == initial_enabled_res_1);
        QVERIFY(res_1->internal_id() == id_1);
        qDebug() << "res_1 got back to its initial state.";

        QVERIFY(!res_2->enable(initial_enabled_res_2 ? EnableAction::ENABLE
                                                     : EnableAction::DISABLE));
        QVERIFY(res_2->enabled() == initial_enabled_res_2);
        QVERIFY(res_2->internal_id() == id_2);
    }

    void testUpdateCheckColumn()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        ResourceFolderModel mod_model(tmp.path(),
                                      ResourceFolderModel::Kind::Mod, true);
        const int mod_update_col =
            mod_model.columnIndex(ResourceFolderModel::Column::UpdateChecks);
        QCOMPARE(mod_model
                     .headerData(mod_update_col, Qt::Horizontal,
                                 Qt::DisplayRole)
                     .toString(),
                 u"Update checks"_s);
        QCOMPARE(mod_model
                     .headerData(mod_update_col, Qt::Horizontal,
                                 Qt::ToolTipRole)
                     .toString(),
                 u"Are update checks enabled?"_s);

        ResourceFolderModel rp_model(
            tmp.path(), ResourceFolderModel::Kind::ResourcePack, true);
        QCOMPARE(
            rp_model
                .headerData(
                    rp_model.columnIndex(
                        ResourceFolderModel::Column::UpdateChecks),
                    Qt::Horizontal, Qt::DisplayRole)
                .toString(),
            u"Update checks"_s);

        ResourceFolderModel dp_model(tmp.path(),
                                     ResourceFolderModel::Kind::DataPack, true);
        QCOMPARE(
            dp_model
                .headerData(
                    dp_model.columnIndex(
                        ResourceFolderModel::Column::UpdateChecks),
                    Qt::Horizontal, Qt::DisplayRole)
                .toString(),
            u"Update checks"_s);

        ResourceFolderModel sp_model(
            tmp.path(), ResourceFolderModel::Kind::ShaderPack, true);
        QCOMPARE(
            sp_model
                .headerData(
                    sp_model.columnIndex(
                        ResourceFolderModel::Column::UpdateChecks),
                    Qt::Horizontal, Qt::DisplayRole)
                .toString(),
            u"Update checks"_s);

        QSignalSpy spy(&mod_model, &ResourceFolderModel::updateFinished);
        QVERIFY(mod_model.installResource(mod_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(mod_model.size(), 1);

        const QModelIndex update_idx = mod_model.index(0, mod_update_col);
        QCOMPARE(mod_model.data(update_idx, Qt::DisplayRole).toString(),
                 u"No"_s);
        QVERIFY(!mod_model.data(update_idx, Qt::DecorationRole).isValid());
        QCOMPARE(mod_model.data(update_idx, Qt::ToolTipRole).toString(),
                 u"No update metadata"_s);

        auto meta = std::make_shared<Metadata::ModStruct>();
        meta->name = u"SuperCoolMod"_s;
        meta->filename = u"supercoolmod.jar"_s;
        meta->do_updates = u"true"_s;
        mod_model.at(0)->setMetadata(std::move(meta));
        QCOMPARE(mod_model.data(update_idx, Qt::DisplayRole).toString(),
                 u"Yes"_s);
        QVERIFY(!mod_model.data(update_idx, Qt::DecorationRole).isValid());
        QCOMPARE(mod_model.data(update_idx, Qt::ToolTipRole).toString(),
                 u"Update checks are enabled"_s);

        mod_model.at(0)->metadata()->do_updates = u"false"_s;
        QCOMPARE(mod_model.data(update_idx, Qt::DisplayRole).toString(),
                 u"No"_s);
        QVERIFY(!mod_model.data(update_idx, Qt::DecorationRole).isValid());
        QCOMPARE(mod_model.data(update_idx, Qt::ToolTipRole).toString(),
                 u"Update checks are disabled"_s);
    }

    void testFilterMatchesFilename()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        ResourceFolderModel mod_model(tmp.path(),
                                      ResourceFolderModel::Kind::Mod, true);
        QSignalSpy spy(&mod_model, &ResourceFolderModel::updateFinished);
        QVERIFY(mod_model.installResource(mod_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(mod_model.size(), 1);

        auto meta = std::make_shared<Metadata::ModStruct>();
        meta->name = u"Completely Different Display Name"_s;
        meta->filename = u"supercoolmod.jar"_s;
        mod_model.at(0)->setMetadata(std::move(meta));
        QCOMPARE(mod_model.at(0)->name(),
                 u"Completely Different Display Name"_s);

        auto* proxy = mod_model.createFilterProxyModel(&mod_model);
        proxy->setSourceModel(&mod_model);
        proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

        proxy->setFilterRegularExpression(u"Display Name"_s);
        QCOMPARE(proxy->rowCount(), 1);

        proxy->setFilterRegularExpression(u"supercoolmod\\.jar"_s);
        QCOMPARE(proxy->rowCount(), 1);

        proxy->setFilterRegularExpression(u"unrelated_query"_s);
        QCOMPARE(proxy->rowCount(), 0);

        QVERIFY(mod_model.at(0)->enable(EnableAction::DISABLE));
        proxy->setFilterRegularExpression(u"\\.disabled"_s);
        QCOMPARE(proxy->rowCount(), 1);
    }

    void testAdditiveModeWhileLocked()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString rp_zip = QFINDTESTDATA(
            "testdata/ResourcePackParse/test_resource_pack_idk.zip");
        const QString sp_zip =
            QFINDTESTDATA("testdata/ShaderPackParse/shaderpack1.zip");
        QVERIFY(!rp_zip.isEmpty());
        QVERIFY(!sp_zip.isEmpty());

        ResourceFolderModel model(
            tmp.path(), ResourceFolderModel::Kind::ResourcePack, true);
        model.enableAdding(true);

        // Install initial pack while unlocked
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.installResource(rp_zip));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 1);

        // Lock interaction (simulating a running instance)
        model.disableInteraction(true);
        QVERIFY(!model.canInteract());
        QVERIFY(model.canAdd());

        const QModelIndex first = model.index(0, 0);
        QVERIFY(model.flags(first).testFlag(Qt::ItemIsDropEnabled));
        QVERIFY(!model.flags(first).testFlag(Qt::ItemIsUserCheckable));

        // Destructive actions must be blocked while locked
        QVERIFY(!model.setResourceEnabled({first}, EnableAction::DISABLE));
        QVERIFY(!model.deleteResources({first}));
        QCOMPARE(model.size(), 1);

        // Overwriting an existing file must be blocked while locked
        QVERIFY(!model.installResource(rp_zip));

        // Adding a brand-new file must succeed while locked
        spy.clear();
        QVERIFY(model.installResource(sp_zip));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 2);

        // Disabling additive mode blocks installing even brand-new files
        model.enableAdding(false);
        QVERIFY(!model.canAdd());
        QVERIFY(!model.flags(first).testFlag(Qt::ItemIsDropEnabled));
        const QString tp_zip = QFINDTESTDATA(
            "testdata/TexturePackParse/test_texture_pack_idk.zip");
        QVERIFY(!tp_zip.isEmpty());
        QVERIFY(!model.installResource(tp_zip));
    }

    void testWatchMissingAndLazilyCreatedIndexDir()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        QVERIFY(!model.indexDir().exists());

        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.startWatching());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        // Watching must not eagerly create an empty .index directory.
        QVERIFY(!model.indexDir().exists());

        // Creating .index while watching must attach the watcher dynamically.
        spy.clear();
        QVERIFY(QDir().mkpath(model.indexDir().absolutePath()));
        QVERIFY2(waitForUpdate(spy),
                 "Creating .index did not trigger an update.");

        // Writing a metadata file inside the newly watched .index directory
        // must trigger another update.
        spy.clear();
        QFile meta_file(
            FS::pathCombine(model.indexDir().absolutePath(), u"sample.pw.toml"_s));
        QVERIFY(meta_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        meta_file.write("filename = 'sample.jar'\n");
        meta_file.close();
        QVERIFY2(waitForUpdate(spy),
                 "Writing inside lazily created .index did not trigger update.");

        QVERIFY(model.stopWatching());

        // Deleting the base directory before restarting watching must recover
        // cleanly by ensuring the directory exists again.
        QVERIFY(QDir(mods_dir).removeRecursively());
        QVERIFY(!QDir(mods_dir).exists());

        spy.clear();
        QVERIFY(model.startWatching());
        QVERIFY(QDir(mods_dir).exists());
        QVERIFY2(waitForUpdate(spy),
                 "Restarting watching after deletion did not finish update.");
        QVERIFY(model.stopWatching());
    }

    void testDisabledSuffixHelpersAndConflicts()
    {
        QCOMPARE(Resource::stripDisabledSuffix(u"mod.jar"_s), u"mod.jar"_s);
        QCOMPARE(Resource::stripDisabledSuffix(u"mod.jar.disabled"_s),
                 u"mod.jar"_s);
        QCOMPARE(Resource::stripDisabledSuffix(u"mod.jar.DISABLED"_s),
                 u"mod.jar"_s);
        QCOMPARE(Resource::stripDisabledSuffix(u".disabled"_s),
                 u".disabled"_s);
        QCOMPARE(Resource::stripDisabledSuffix(u"/mods/.disabled"_s),
                 u"/mods/.disabled"_s);

        QCOMPARE(Resource::withDisabledSuffix(u"mod.jar"_s),
                 u"mod.jar.disabled"_s);
        QCOMPARE(Resource::withDisabledSuffix(u"mod.jar.disabled"_s),
                 u"mod.jar.disabled"_s);
        QCOMPARE(Resource::withDisabledSuffix(u"mod.jar.DISABLED"_s),
                 u"mod.jar.DISABLED"_s);
        QCOMPARE(Resource::withDisabledSuffix(QString()), QString());

        QCOMPARE(Resource::toggleDisabledSuffix(u"mod.jar"),
                 u"mod.jar.disabled"_s);
        QCOMPARE(Resource::toggleDisabledSuffix(u"mod.jar.disabled"),
                 u"mod.jar"_s);
        QCOMPARE(Resource::toggleDisabledSuffix(u"mod.jar.DISABLED"),
                 u"mod.jar"_s);
        QCOMPARE(Resource::toggleDisabledSuffix(u""), QString());

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        const QString staging_dir = FS::pathCombine(tmp.path(), u"staging"_s);
        QVERIFY(QDir().mkpath(staging_dir));
        const QString disabled_src =
            FS::pathCombine(staging_dir, u"supercoolmod.jar.disabled"_s);
        QVERIFY(QFile::copy(mod_src, disabled_src));

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        model.enableAdding(true);

        // Install enabled mod, then verify conflict detection in both directions
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.installResource(mod_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QVERIFY(model.hasResourceFile(u"supercoolmod.jar"));
        QVERIFY(model.hasResourceFile(u"supercoolmod.jar.disabled"));

        // While locked, installing a .disabled file over an enabled file fails
        model.disableInteraction(true);
        QVERIFY(!model.installResource(disabled_src));
        QVERIFY(QFile::exists(FS::pathCombine(mods_dir, u"supercoolmod.jar"_s)));
        QVERIFY(!QFile::exists(
            FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s)));

        // While unlocked, installing the .disabled file replaces the enabled one
        model.disableInteraction(false);
        spy.clear();
        QVERIFY(model.installResource(disabled_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QVERIFY(
            !QFile::exists(FS::pathCombine(mods_dir, u"supercoolmod.jar"_s)));
        QVERIFY(QFile::exists(
            FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s)));
        QCOMPARE(model.size(), 1);
        QVERIFY(!model.at(0)->enabled());

        // Uninstall by base (metadata) filename removes the .disabled file
        spy.clear();
        QVERIFY(model.uninstallResource(u"supercoolmod.jar"_s));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 0);
        QVERIFY(!QFile::exists(
            FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s)));
    }

    void testIndexedLoadWithDisabledAndDuplicateMod()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        const QString index_dir = FS::pathCombine(mods_dir, u".index"_s);
        QVERIFY(QDir().mkpath(index_dir));

        QFile meta_file(FS::pathCombine(index_dir, u"supercoolmod.pw.toml"_s));
        QVERIFY(meta_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        meta_file.write(
            "name = 'SuperCoolMod'\n"
            "filename = 'supercoolmod.jar'\n"
            "side = 'both'\n"
            "[download]\n"
            "mode = 'url'\n"
            "url = 'https://example.invalid/supercoolmod.jar'\n"
            "hash-format = 'sha1'\n"
            "hash = 'deadbeef'\n"
            "[update.modrinth]\n"
            "mod-id = 'abc123'\n"
            "version = 'ver1'\n");
        meta_file.close();

        // Disabled mod alone reconciles with .index metadata
        const QString disabled_path =
            FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
        QVERIFY(QFile::copy(mod_src, disabled_path));

        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.update());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 1);
        QVERIFY(!model.at(0)->enabled());
        QCOMPARE(model.at(0)->status(), ModStatus::Installed);
        QVERIFY(model.at(0)->metadata() != nullptr);
        QCOMPARE(model.at(0)->metadata()->slug, u"supercoolmod"_s);

        // When both enabled and disabled files exist, neither erases the other
        const QString enabled_path =
            FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
        QVERIFY(QFile::copy(mod_src, enabled_path));

        spy.clear();
        QVERIFY(model.update());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 2);
    }

    void testOrphanMetadataRejectsTraversalFilename()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        const QString index_dir = FS::pathCombine(mods_dir, u".index"_s);
        QVERIFY(QDir().mkpath(index_dir));

        const QString outside_file =
            FS::pathCombine(tmp.path(), u"important.txt"_s);
        QFile outside(outside_file);
        QVERIFY(outside.open(QIODevice::WriteOnly | QIODevice::Truncate));
        outside.write("keep me");
        outside.close();

        // First load with m_first_folder_load=true is bypassed after one scan;
        // do an initial empty scan so the second scan runs with clean=false.
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.update());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        QFile evil_meta(FS::pathCombine(index_dir, u"evil.pw.toml"_s));
        QVERIFY(evil_meta.open(QIODevice::WriteOnly | QIODevice::Truncate));
        evil_meta.write(
            "name = 'Evil'\n"
            "filename = '../important.txt'\n"
            "side = 'both'\n"
            "[download]\n"
            "mode = 'url'\n"
            "url = 'https://example.invalid/evil.jar'\n"
            "hash-format = 'sha1'\n"
            "hash = 'deadbeef'\n"
            "[update.modrinth]\n"
            "mod-id = 'evilid'\n"
            "version = 'ver1'\n");
        evil_meta.close();

        spy.clear();
        QVERIFY(model.update());
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 0);
        QVERIFY(QFile::exists(outside_file));
    }

    void testInstallResourcePreservesExistingOnSelfLink()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());
        const auto expected_bytes = FS::read(mod_src);
        QVERIFY(bool(expected_bytes));

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.installResource(mod_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");

        const QString installed_path =
            FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
        QVERIFY(QFileInfo::exists(installed_path));

#ifndef Q_OS_WIN
        // Symlink pointing to the already-installed file must not delete it.
        const QString link_dir = FS::pathCombine(tmp.path(), u"links"_s);
        QVERIFY(QDir().mkpath(link_dir));
        const QString self_link =
            FS::pathCombine(link_dir, u"supercoolmod.jar"_s);
        QVERIFY(QFile::link(installed_path, self_link));

        QVERIFY(!model.installResource(self_link));
        QVERIFY(QFileInfo::exists(installed_path));
        const auto still_intact = FS::read(installed_path);
        QVERIFY(bool(still_intact));
        QCOMPARE(still_intact.value(), expected_bytes.value());

        // Symlink pointing to the enabled file installed as its .disabled twin
        // must copy to a temporary file before removing the twin.
        const QString twin_link =
            FS::pathCombine(link_dir, u"supercoolmod.jar.disabled"_s);
        QVERIFY(QFile::link(installed_path, twin_link));

        spy.clear();
        QVERIFY(model.installResource(twin_link));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        const QString disabled_path =
            FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
        QVERIFY(!QFileInfo::exists(installed_path));
        QVERIFY(QFileInfo::exists(disabled_path));
        const auto twin_bytes = FS::read(disabled_path);
        QVERIFY(bool(twin_bytes));
        QCOMPARE(twin_bytes.value(), expected_bytes.value());
#endif

        // Failed replace (target occupied by directory) cleans up its temp file
        // and leaves the existing directory untouched.
        const QString blocked_dir = FS::pathCombine(tmp.path(), u"blocked"_s);
        ResourceFolderModel blocked_model(blocked_dir,
                                          ResourceFolderModel::Kind::Mod, true);
        const QString occupying_dir =
            FS::pathCombine(blocked_dir, u"supercoolmod.jar"_s);
        QVERIFY(QDir().mkpath(occupying_dir));
        QVERIFY(!blocked_model.installResource(mod_src));
        QVERIFY(QDir(occupying_dir).exists());
        const QStringList leftover_tmps = QDir(blocked_dir).entryList(
            {u".polymc-*"_s, u".tmp-*"_s}, QDir::AllEntries | QDir::Hidden);
        QVERIFY(leftover_tmps.isEmpty());
    }

    void testReadOnlySkipsDirCreationAndOrphanCleanup()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // Missing folder must not be created when read_only is true.
        const QString missing_mods =
            FS::pathCombine(tmp.path(), u"missing_mods"_s);
        ResourceFolderModel missing_model(
            missing_mods, ResourceFolderModel::Kind::Mod, true, nullptr, true);
        QVERIFY(missing_model.isReadOnly());
        QVERIFY(!missing_model.canInteract());
        QVERIFY(!missing_model.canAdd());
        QVERIFY(!QDir(missing_mods).exists());
        QVERIFY(!missing_model.startWatching());
        QVERIFY(!QDir(missing_mods).exists());

        QSignalSpy missing_spy(&missing_model,
                               &ResourceFolderModel::updateFinished);
        QVERIFY(missing_model.update());
        QVERIFY2(waitForUpdate(missing_spy),
                 "Timer has expired. The update never finished.");
        QVERIFY(!QDir(missing_mods).exists());

        // Orphan .index/*.pw.toml must survive first load in read-only mode.
        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        const QString index_dir = FS::pathCombine(mods_dir, u".index"_s);
        QVERIFY(QDir().mkpath(index_dir));
        const QString orphan_meta =
            FS::pathCombine(index_dir, u"in-flight.pw.toml"_s);
        QVERIFY(bool(FS::write(
            orphan_meta,
            QByteArray(
                "name = 'InFlight'\n"
                "filename = 'in-flight.jar'\n"
                "side = 'both'\n"
                "[download]\n"
                "mode = 'url'\n"
                "url = 'https://example.invalid/in-flight.jar'\n"
                "hash-format = 'sha1'\n"
                "hash = 'deadbeef'\n"
                "[update.modrinth]\n"
                "mod-id = 'INFLIGHT'\n"
                "version = 'v1'\n"))));

        ResourceFolderModel ro_model(mods_dir, ResourceFolderModel::Kind::Mod,
                                     true, nullptr, true);
        QSignalSpy ro_spy(&ro_model, &ResourceFolderModel::updateFinished);
        QVERIFY(ro_model.update());
        QVERIFY2(waitForUpdate(ro_spy),
                 "Timer has expired. The update never finished.");
        QVERIFY(QFileInfo::exists(orphan_meta));

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());
        QVERIFY(!ro_model.installResource(mod_src));
        QVERIFY(!ro_model.uninstallResource(u"in-flight.jar"_s));
        QVERIFY(!ro_model.startWatching({mods_dir}));
        QCOMPARE(ro_model.supportedDropActions(), Qt::IgnoreAction);
        QMimeData ro_mime;
        ro_mime.setUrls({QUrl::fromLocalFile(mod_src)});
        QVERIFY(!ro_model.dropMimeData(&ro_mime, Qt::CopyAction, 0, 0,
                                       QModelIndex()));

        // Seed a real file and verify read-only flags() drops checkable & drop.
        const QString seeded =
            FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
        QVERIFY(QFile::copy(mod_src, seeded));
        ro_spy.clear();
        QVERIFY(ro_model.update());
        QVERIFY2(waitForUpdate(ro_spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(ro_model.size(), 2);
        for (int row = 0; row < ro_model.rowCount(); ++row)
        {
            const Qt::ItemFlags ro_flags =
                ro_model.flags(ro_model.index(row, 0));
            QVERIFY(!ro_flags.testFlag(Qt::ItemIsUserCheckable));
            QVERIFY(!ro_flags.testFlag(Qt::ItemIsDropEnabled));
        }
    }

    void testInstallResourceRollsBackWhenTwinRemovalFails()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        // Case 1: target did not exist, twin is an unremovable directory ->
        // install fails and newly installed target is removed.
        {
            const QString mods_dir = FS::pathCombine(tmp.path(), u"case1"_s);
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      false);
            const QString blocking_twin =
                FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
            QVERIFY(QDir().mkpath(blocking_twin));

            const auto res = model.installResource(mod_src);
            QVERIFY(!bool(res));
            QVERIFY(!QFileInfo::exists(
                FS::pathCombine(mods_dir, u"supercoolmod.jar"_s)));
            QVERIFY(QDir(blocking_twin).exists());
            const QStringList leftover_tmps = QDir(mods_dir).entryList(
                {u".polymc-*"_s, u".tmp-*"_s}, QDir::AllEntries | QDir::Hidden);
            QVERIFY(leftover_tmps.isEmpty());
        }

        // Case 2: target already existed with previous bytes (even read-only),
        // twin cannot be removed -> install fails and previous target is
        // restored with no temp artifacts left behind.
        {
            const QString mods_dir = FS::pathCombine(tmp.path(), u"case2"_s);
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      false);
            const QString existing_target =
                FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
            const QByteArray previous_bytes("PREVIOUS_MOD_BYTES");
            QVERIFY(bool(FS::write(existing_target, previous_bytes)));
            const QFileDevice::Permissions orig_perms =
                QFile::permissions(existing_target);
            QVERIFY(QFile::setPermissions(
                existing_target,
                orig_perms & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser |
                               QFileDevice::WriteGroup |
                               QFileDevice::WriteOther)));
            const QString blocking_twin =
                FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
            QVERIFY(QDir().mkpath(blocking_twin));

            const auto res = model.installResource(mod_src);
            QVERIFY(QFile::setPermissions(existing_target, orig_perms));
            QVERIFY(!bool(res));
            const auto restored = FS::read(existing_target);
            QVERIFY(bool(restored));
            QCOMPARE(restored.value(), previous_bytes);
            QVERIFY(QDir(blocking_twin).exists());
            const QStringList leftover_tmps = QDir(mods_dir).entryList(
                {u".polymc-*"_s, u".tmp-*"_s}, QDir::AllEntries | QDir::Hidden);
            QVERIFY(leftover_tmps.isEmpty());
        }

        // Case 3: successful replace of read-only existing target with twin
        // cleans up backup temp file cleanly (no artifact leaked into model).
        {
            const QString mods_dir = FS::pathCombine(tmp.path(), u"case3"_s);
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      false);
            const QString existing_target =
                FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
            const QString removable_twin =
                FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
            QVERIFY(bool(FS::write(existing_target, QByteArray("OLD_RO"))));
            QVERIFY(bool(FS::write(removable_twin, QByteArray("OLD_TWIN"))));
            const QFileDevice::Permissions orig_perms =
                QFile::permissions(existing_target);
            QVERIFY(QFile::setPermissions(
                existing_target,
                orig_perms & ~(QFileDevice::WriteOwner | QFileDevice::WriteUser |
                               QFileDevice::WriteGroup |
                               QFileDevice::WriteOther)));

            QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
            const auto res = model.installResource(mod_src);
            QVERIFY(bool(res));
            QVERIFY2(waitForUpdate(spy),
                     "Timer has expired. The update never finished.");
            QVERIFY(!QFileInfo::exists(removable_twin));
            QCOMPARE(model.size(), 1);
            const QStringList leftover_tmps = QDir(mods_dir).entryList(
                {u".polymc-*"_s, u".tmp-*"_s}, QDir::AllEntries | QDir::Hidden);
            QVERIFY(leftover_tmps.isEmpty());
        }

#ifndef Q_OS_WIN
        // Case 4: symlink-to-directory at target must be rejected without
        // destroying the symlink even when a blocking twin directory exists.
        {
            const QString mods_dir = FS::pathCombine(tmp.path(), u"case4"_s);
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      false);
            const QString external_dir =
                FS::pathCombine(tmp.path(), u"ext_dir"_s);
            QVERIFY(QDir().mkpath(external_dir));
            const QString target_link =
                FS::pathCombine(mods_dir, u"supercoolmod.jar"_s);
            QVERIFY(QFile::link(external_dir, target_link));
            const QString blocking_twin =
                FS::pathCombine(mods_dir, u"supercoolmod.jar.disabled"_s);
            QVERIFY(QDir().mkpath(blocking_twin));

            const auto res = model.installResource(mod_src);
            QVERIFY(!bool(res));
            QVERIFY(QFileInfo(target_link).isSymLink());
            QVERIFY(QFileInfo(target_link).isDir());
            QVERIFY(QDir(blocking_twin).exists());
        }
#endif
    }

    void testDeleteResourcesReturnsFalseWhenDestroyFails()
    {
#ifdef Q_OS_WIN
        QSKIP("POSIX directory permissions test");
#else
        if (::geteuid() == 0)
        {
            QSKIP("Cannot test permission denial as root");
        }
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString mod_src =
            QFINDTESTDATA("testdata/ResourcePackParse/supercoolmod.jar");
        QVERIFY(!mod_src.isEmpty());

        const QString mods_dir = FS::pathCombine(tmp.path(), u"mods"_s);
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  false);
        QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
        QVERIFY(model.installResource(mod_src));
        QVERIFY2(waitForUpdate(spy),
                 "Timer has expired. The update never finished.");
        QCOMPARE(model.size(), 1);

        const QFileDevice::Permissions orig_perms = QFile::permissions(mods_dir);
        QVERIFY(QFile::setPermissions(
            mods_dir,
            QFileDevice::ReadOwner | QFileDevice::ExeOwner |
                QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                QFileDevice::ReadOther | QFileDevice::ExeOther));

        const bool deleted = model.deleteResources({model.index(0, 0)});
        QVERIFY(QFile::setPermissions(mods_dir, orig_perms));

        QVERIFY(!deleted);
        QVERIFY(QFileInfo::exists(
            FS::pathCombine(mods_dir, u"supercoolmod.jar"_s)));
#endif
    }
};

QTEST_GUILESS_MAIN(ResourceFolderModelTest)

#include "ResourceFolderModel_test.moc"
