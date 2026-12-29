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

#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include "FileSystem.h"
#include "InstanceGroups.h"
#include "InstanceList.h"
#include "InstanceTask.h"
#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

namespace
{

bool writeStagedInstance(const QString& staging_dir, const QString& name)
{
    if (!FS::ensureFolderPathExists(staging_dir))
    {
        return false;
    }
    const QByteArray cfg =
        u"InstanceType=OneSix\nname=%1\niconKey=default\n"_s.arg(name).toUtf8();
    return static_cast<bool>(
        FS::write(FS::pathCombine(staging_dir, u"instance.cfg"_s), cfg));
}

}  // namespace

class InstanceGroupsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_load_missing_file_marks_loaded()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(inst_dir));

        InstanceGroups groups;
        QVERIFY(!groups.isLoaded());
        groups.load(inst_dir);
        QVERIFY(groups.isLoaded());
    }

    void test_second_staged_instance_keeps_group_in_fresh_dir()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(inst_dir));

        auto global = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"polymc.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const QString stage1 = list.getStagedInstancePath();
        QVERIFY(writeStagedInstance(stage1, u"First Instance"_s));
        QVERIFY(list.commitStagedInstance(
            stage1, InstanceName(u"First Instance"_s, {}), u"Main"_s, false));

        const QString stage2 = list.getStagedInstancePath();
        QVERIFY(writeStagedInstance(stage2, u"Second Instance"_s));
        QVERIFY(list.commitStagedInstance(
            stage2, InstanceName(u"Second Instance"_s, {}), u"Backups"_s,
            false));

        QCOMPARE(list.count(), 2);
        QCOMPARE(list.getInstanceGroup(u"First Instance"_s), u"Main"_s);
        QCOMPARE(list.getInstanceGroup(u"Second Instance"_s), u"Backups"_s);

        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        QCOMPARE(reloaded.getInstanceGroup(u"First Instance"_s), u"Main"_s);
        QCOMPARE(reloaded.getInstanceGroup(u"Second Instance"_s), u"Backups"_s);
    }

    void test_first_staged_instance_keeps_group_with_existing_file()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = FS::pathCombine(temp.path(), u"instances"_s);
        QVERIFY(FS::ensureFolderPathExists(inst_dir));

        const QByteArray preexisting_groups =
            R"({"formatVersion":1,"groups":{"Archived":{"hidden":true,"instances":[]}}})";
        QVERIFY(FS::write(FS::pathCombine(inst_dir, u"instgroups.json"_s),
                          preexisting_groups));

        auto global = std::make_shared<SettingsObject>(
            FS::pathCombine(temp.path(), u"polymc.cfg"_s));
        InstanceList list(global, inst_dir);
        QCOMPARE(list.loadList(), InstanceList::NoError);

        const QString stage = list.getStagedInstancePath();
        QVERIFY(writeStagedInstance(stage, u"Fresh Pack"_s));
        QVERIFY(list.commitStagedInstance(
            stage, InstanceName(u"Fresh Pack"_s, {}), u"Active"_s, false));

        QCOMPARE(list.getInstanceGroup(u"Fresh Pack"_s), u"Active"_s);
        QVERIFY(list.isGroupCollapsed(u"Archived"_s));

        InstanceList reloaded(global, inst_dir);
        QCOMPARE(reloaded.loadList(), InstanceList::NoError);
        QCOMPARE(reloaded.getInstanceGroup(u"Fresh Pack"_s), u"Active"_s);
    }
};

QTEST_GUILESS_MAIN(InstanceGroupsTest)

#include "InstanceGroups_test.moc"
