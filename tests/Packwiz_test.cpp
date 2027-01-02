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

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <minecraft/mod/tasks/LocalModUpdateTask.h>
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

    void roundTripCurseforge64BitIds()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir index_dir(tmp.path());

        Packwiz::V1::Mod written;
        written.slug = u"big-id-mod"_s;
        written.name = u"Big ID Mod"_s;
        written.filename = u"big-id-mod.jar"_s;
        written.mode = u"metadata:curseforge"_s;
        written.url = QUrl(u"https://edge.forgecdn.net/files/1/2/big.jar"_s);
        written.hash_format = u"sha1"_s;
        written.hash = u"0123456789abcdef0123456789abcdef01234567"_s;
        written.provider = ModPlatform::Provider::FLAME;
        written.file_id = QVariant::fromValue<qint64>(5000000001LL);
        written.project_id = QVariant::fromValue<qint64>(3000000002LL);

        const auto save_res = Packwiz::V1::updateModIndex(index_dir, written);
        QVERIFY2(save_res, qPrintable(save_res ? QString() : save_res.error()));

        const auto read_res =
            Packwiz::V1::getIndexForMod(index_dir, u"big-id-mod"_s);
        QVERIFY2(read_res, qPrintable(read_res ? QString() : read_res.error()));
        QCOMPARE(read_res.value().file_id.toLongLong(), 5000000001LL);
        QCOMPARE(read_res.value().project_id.toLongLong(), 3000000002LL);

        // Missing integer project-id must be rejected instead of defaulting to 0
        QFile bad_file(index_dir.absoluteFilePath(u"bad-cf.pw.toml"_s));
        QVERIFY(bad_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        bad_file.write(
            "name = 'Bad CF'\n"
            "filename = 'bad.jar'\n"
            "side = 'both'\n"
            "[download]\n"
            "mode = 'metadata:curseforge'\n"
            "url = 'https://example.invalid/bad.jar'\n"
            "hash-format = 'sha1'\n"
            "hash = 'deadbeef'\n"
            "[update.curseforge]\n"
            "file-id = 'not-an-int'\n"
            "project-id = 'not-an-int'\n");
        bad_file.close();
        QVERIFY(!Packwiz::V1::getIndexForMod(index_dir, u"bad-cf"_s));
    }

    void localModUpdateCleansStaleSlugOnRename()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir index_dir(tmp.path());

        ModPlatform::IndexedPack pack;
        pack.addonId = u"proj123"_s;
        pack.provider = ModPlatform::Provider::MODRINTH;
        pack.name = u"Example Mod"_s;
        pack.slug = u"old-slug"_s;

        ModPlatform::IndexedVersion v1;
        v1.fileId = u"ver1"_s;
        v1.fileName = u"example-1.0.jar"_s;
        v1.downloadUrl = u"https://example.invalid/example-1.0.jar"_s;
        v1.hash_type = u"sha1"_s;
        v1.hash = QString(40, u'1');

        LocalModUpdateTask first(index_dir, pack, v1);
        first.start();
        QVERIFY(first.wasSuccessful());
        QVERIFY(QFile::exists(index_dir.absoluteFilePath(u"old-slug.pw.toml"_s)));

        pack.slug = u"new-slug"_s;
        ModPlatform::IndexedVersion v2 = v1;
        v2.fileId = u"ver2"_s;
        v2.fileName = u"example-2.0.jar"_s;

        const auto found = LocalModUpdateTask::findExisting(index_dir, pack);
        QVERIFY(found.has_value());
        QCOMPARE(found->slug, u"old-slug"_s);

        LocalModUpdateTask second(index_dir, pack, v2);
        second.start();
        QVERIFY(second.wasSuccessful());
        QVERIFY(!QFile::exists(index_dir.absoluteFilePath(u"old-slug.pw.toml"_s)));
        QVERIFY(QFile::exists(index_dir.absoluteFilePath(u"new-slug.pw.toml"_s)));
    }
};

QTEST_GUILESS_MAIN(PackwizTest)

#include "Packwiz_test.moc"
