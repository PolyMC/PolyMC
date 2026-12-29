// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 */

#include <QTest>
#include <QDir>
#include <QUrl>

#include <modplatform/ModIndex.h>
#include <modplatform/packwiz/Packwiz.h>

using namespace Qt::StringLiterals;

class PackwizTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // Files taken from https://github.com/packwiz/packwiz-example-pack
    void loadFromFile_Modrinth()
    {
        QString source = QFINDTESTDATA("testdata/Packwiz");

        QDir index_dir(source);
        QString slug_mod(u"borderless-mining"_s);
        QString file_name = slug_mod + u".pw.toml"_s;
        QVERIFY(index_dir.entryList().contains(file_name));

        const auto metadata_res = Packwiz::V1::getIndexForMod(index_dir, slug_mod);

        QVERIFY2(metadata_res,
                 qPrintable(metadata_res ? QString() : metadata_res.error()));
        const auto& metadata = metadata_res.value();

        QCOMPARE(metadata.name, u"Borderless Mining"_s);
        QCOMPARE(metadata.filename, u"borderless-mining-1.1.1+1.18.jar"_s);
        QCOMPARE(metadata.side, u"client"_s);

        QCOMPARE(metadata.url,
                 QUrl(u"https://cdn.modrinth.com/data/kYq5qkSL/versions/"
                      "1.1.1+1.18/borderless-mining-1.1.1+1.18.jar"_s));
        QCOMPARE(metadata.hash_format, u"sha512"_s);
        QCOMPARE(
            metadata.hash,
            u"c8fe6e15ddea32668822dddb26e1851e5f03834be4bcb2eff9c0da7fdc086a9b6c"
            "ead78e31a44d3bc66335cba11144ee0337c6d5346f1ba63623064499b3188d"_s);

        QCOMPARE(metadata.provider, ModPlatform::Provider::MODRINTH);
        QCOMPARE(metadata.version(), u"ug2qKTPR"_s);
        QCOMPARE(metadata.mod_id(), u"kYq5qkSL"_s);
    }

    void loadFromFile_Curseforge()
    {
        QString source = QFINDTESTDATA("testdata/Packwiz");

        QDir index_dir(source);
        QString name_mod(u"screenshot-to-clipboard-fabric.pw.toml"_s);
        QVERIFY(index_dir.entryList().contains(name_mod));

        // Try without the .pw.toml at the end
        name_mod.chop(8);

        const auto metadata_res =
            Packwiz::V1::getIndexForMod(index_dir, name_mod);

        QVERIFY2(metadata_res,
                 qPrintable(metadata_res ? QString() : metadata_res.error()));
        const auto& metadata = metadata_res.value();

        QCOMPARE(metadata.name, u"Screenshot to Clipboard (Fabric)"_s);
        QCOMPARE(metadata.filename, u"screenshot-to-clipboard-1.0.7-fabric.jar"_s);
        QCOMPARE(metadata.side, u"both"_s);

        QCOMPARE(metadata.url,
                 QUrl(u"https://edge.forgecdn.net/files/3509/43/"
                      "screenshot-to-clipboard-1.0.7-fabric.jar"_s));
        QCOMPARE(metadata.hash_format, u"murmur2"_s);
        QCOMPARE(metadata.hash, u"1781245820"_s);

        QCOMPARE(metadata.provider, ModPlatform::Provider::FLAME);
        QCOMPARE(metadata.file_id, 3509043);
        QCOMPARE(metadata.project_id, 327154);
    }
};

QTEST_GUILESS_MAIN(PackwizTest)

#include "Packwiz_test.moc"
