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
#include <minecraft/mod/ShaderPack.h>
#include <minecraft/mod/tasks/LocalShaderPackParseTask.h>

using namespace Qt::StringLiterals;

class ShaderPackParseTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_parseZIP()
    {
        const QString source = QFINDTESTDATA("testdata/ShaderPackParse");
        const QString zip_sp = FS::pathCombine(source, u"shaderpack1.zip"_s);
        ShaderPack pack{QFileInfo(zip_sp)};

        const bool valid = ShaderPackUtils::processZIP(pack);

        QVERIFY(pack.packFormat() == ShaderPackFormat::VALID);
        QVERIFY(valid);
    }

    void test_parseFolder()
    {
        const QString source = QFINDTESTDATA("testdata/ShaderPackParse");
        const QString folder_sp = FS::pathCombine(source, u"shaderpack2"_s);
        ShaderPack pack{QFileInfo(folder_sp)};

        const bool valid = ShaderPackUtils::processFolder(pack);

        QVERIFY(pack.packFormat() == ShaderPackFormat::VALID);
        QVERIFY(valid);
    }

    void test_parseInvalidZIP()
    {
        const QString source = QFINDTESTDATA("testdata/ShaderPackParse");
        const QString zip_sp = FS::pathCombine(source, u"shaderpack3.zip"_s);
        ShaderPack pack{QFileInfo(zip_sp)};

        const bool valid = ShaderPackUtils::process(pack);

        QVERIFY(pack.packFormat() == ShaderPackFormat::INVALID);
        QVERIFY(!valid);
    }
};

QTEST_GUILESS_MAIN(ShaderPackParseTest)

#include "ShaderPackParse_test.moc"
