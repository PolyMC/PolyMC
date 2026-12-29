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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (C) 2022 Rachel Powers <508861+Ryex@users.noreply.github.com>
 */

#include <QFileInfo>
#include <QTest>

#include <FileSystem.h>
#include <minecraft/mod/ResourcePack.h>
#include <minecraft/mod/tasks/LocalResourceParseTask.h>

using namespace Qt::StringLiterals;

class DataPackParseTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_parseZIP()
    {
        const QString source = QFINDTESTDATA("testdata/DataPackParse");
        const QString zip_dp =
            FS::pathCombine(source, u"test_data_pack_boogaloo.zip"_s);
        ResourcePack pack{QFileInfo(zip_dp), ResourcePack::Kind::Data};

        const auto valid = ResourcePackUtils::processZIP(pack);

        QCOMPARE(pack.packFormat(), 4);
        QCOMPARE(pack.description(), u"Some data pack 2 boobgaloo"_s);
        QVERIFY2(valid, valid ? "" : qPrintable(valid.error()));
    }

    void test_parseFolder()
    {
        const QString source = QFINDTESTDATA("testdata/DataPackParse");
        const QString folder_dp = FS::pathCombine(source, u"test_folder"_s);
        ResourcePack pack{QFileInfo(folder_dp), ResourcePack::Kind::Data};

        const auto valid = ResourcePackUtils::processFolder(pack);

        QCOMPARE(pack.packFormat(), 10);
        QCOMPARE(pack.description(), u"Some data pack, maybe"_s);
        QVERIFY2(valid, valid ? "" : qPrintable(valid.error()));
    }

    void test_parseFolder2()
    {
        const QString source = QFINDTESTDATA("testdata/DataPackParse");
        const QString folder_dp =
            FS::pathCombine(source, u"another_test_folder"_s);
        ResourcePack pack{QFileInfo(folder_dp), ResourcePack::Kind::Data};

        const auto valid = ResourcePackUtils::process(pack);

        QCOMPARE(pack.packFormat(), 6);
        QCOMPARE(pack.description(),
                 u"Some data pack three, leaves on the tree"_s);
        QVERIFY2(valid, valid ? "" : qPrintable(valid.error()));
    }
};

QTEST_GUILESS_MAIN(DataPackParseTest)

#include "DataPackParse_test.moc"
