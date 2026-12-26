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

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPair>
#include <QString>
#include <QTemporaryDir>
#include <QTest>
#include <QVector>

#include <ArchiveReader.h>
#include <FileSystem.h>
#include <minecraft/InstanceContentClassifier.h>

using namespace Qt::StringLiterals;

namespace
{
bool createZipWithEntries(const QString& path,
                          const QVector<QPair<QString, QByteArray>>& entries)
{
    QTemporaryDir staging;
    if (!staging.isValid())
    {
        return false;
    }

    Archive::ZipWriter writer;
    if (!writer.open(path))
    {
        return false;
    }

    for (const auto& entry : entries)
    {
        const QString disk_path =
            FS::pathCombine(staging.path(), entry.first);
        if (!FS::writeFile(disk_path, entry.second))
        {
            return false;
        }
        if (!writer.addDiskFile(QFileInfo(disk_path), entry.first))
        {
            return false;
        }
    }

    return writer.close();
}
}  // namespace

class InstanceContentClassifierTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testExistingFixtures()
    {
        const QString rp_zip =
            QFINDTESTDATA("testdata/ResourcePackParse/test_resource_pack_idk.zip");
        QVERIFY(!rp_zip.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(rp_zip)),
                 InstanceContentType::ResourcePack);

        const QString rp_dir =
            QFINDTESTDATA("testdata/ResourcePackParse/test_folder");
        QVERIFY(!rp_dir.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(rp_dir)),
                 InstanceContentType::ResourcePack);

        const QString dp_zip =
            QFINDTESTDATA("testdata/DataPackParse/test_data_pack_boogaloo.zip");
        QVERIFY(!dp_zip.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(dp_zip)),
                 InstanceContentType::DataPack);

        const QString dp_dir =
            QFINDTESTDATA("testdata/DataPackParse/test_folder");
        QVERIFY(!dp_dir.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(dp_dir)),
                 InstanceContentType::DataPack);

        const QString sp_zip =
            QFINDTESTDATA("testdata/ShaderPackParse/shaderpack1.zip");
        QVERIFY(!sp_zip.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(sp_zip)),
                 InstanceContentType::ShaderPack);

        const QString sp_dir =
            QFINDTESTDATA("testdata/ShaderPackParse/shaderpack2");
        QVERIFY(!sp_dir.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(sp_dir)),
                 InstanceContentType::ShaderPack);

        const QString unknown_zip =
            QFINDTESTDATA("testdata/ShaderPackParse/shaderpack3.zip");
        QVERIFY(!unknown_zip.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(unknown_zip)),
                 InstanceContentType::Unknown);

        const QString tp_zip =
            QFINDTESTDATA("testdata/TexturePackParse/test_texture_pack_idk.zip");
        QVERIFY(!tp_zip.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(tp_zip)),
                 InstanceContentType::TexturePack);

        const QString tp_dir =
            QFINDTESTDATA("testdata/TexturePackParse/test_texturefolder");
        QVERIFY(!tp_dir.isEmpty());
        QCOMPARE(classifyInstanceContent(QFileInfo(tp_dir)),
                 InstanceContentType::TexturePack);
    }

    void testArchivesAndDisambiguation()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        // Fabric mod jar (also contains pack.mcmeta, assets, data, and mod shaders)
        const QString fabric_jar = tmp.filePath(u"sodium-fabric.jar"_s);
        QVERIFY(createZipWithEntries(
            fabric_jar,
            {{u"fabric.mod.json"_s, R"({"schemaVersion":1,"id":"sodium"})"},
             {u"pack.mcmeta"_s, R"({"pack":{"pack_format":34}})" },
             {u"assets/sodium/shaders/chunk.fsh"_s, "// glsl"},
             {u"data/sodium/tags/item.json"_s, "{}"}}));
        QVERIFY(isCandidateInstanceDrop(QFileInfo(fabric_jar)));
        QCOMPARE(classifyInstanceContent(QFileInfo(fabric_jar)),
                 InstanceContentType::Mod);

        // Disabled mod jar
        const QString disabled_jar =
            tmp.filePath(u"iris-fabric.jar.disabled"_s);
        QVERIFY(QFile::copy(fabric_jar, disabled_jar));
        QVERIFY(isCandidateInstanceDrop(QFileInfo(disabled_jar)));
        QCOMPARE(classifyInstanceContent(QFileInfo(disabled_jar)),
                 InstanceContentType::Mod);

        // Forge/NeoForge mod zipped with .zip extension
        const QString forge_zip = tmp.filePath(u"create-mod.zip"_s);
        QVERIFY(createZipWithEntries(
            forge_zip,
            {{u"META-INF/neoforge.mods.toml"_s, "modLoader=\"javafml\""},
             {u"pack.mcmeta"_s, R"({"pack":{"pack_format":34}})" },
             {u"assets/create/textures/a.png"_s, "png"}}));
        QCOMPARE(classifyInstanceContent(QFileInfo(forge_zip)),
                 InstanceContentType::Mod);

        // Resource pack that includes vanilla core shaders must stay ResourcePack
        const QString rp_with_shaders = tmp.filePath(u"fancy-core-rp.zip"_s);
        QVERIFY(createZipWithEntries(
            rp_with_shaders,
            {{u"pack.mcmeta"_s, R"({"pack":{"pack_format":34}})" },
             {u"assets/minecraft/shaders/core/rendertype_solid.fsh"_s,
              "// core shader"}}));
        QCOMPARE(classifyInstanceContent(QFileInfo(rp_with_shaders)),
                 InstanceContentType::ResourcePack);

        // Nested GitHub shader pack download (Repo-main/shaders/...)
        const QString nested_shader = tmp.filePath(u"Complementary-main.zip"_s);
        QVERIFY(createZipWithEntries(
            nested_shader,
            {{u"Complementary-main/shaders/gbuffers_terrain.fsh"_s, "// glsl"},
             {u"Complementary-main/shaders/shaders.properties"_s,
              "shadowMapResolution=1024"}}));
        QCOMPARE(classifyInstanceContent(QFileInfo(nested_shader)),
                 InstanceContentType::ShaderPack);

        // World archive with wrapper directory
        const QString world_zip = tmp.filePath(u"MyWorld.zip"_s);
        QVERIFY(createZipWithEntries(
            world_zip,
            {{u"MyWorld/level.dat"_s, "nbt"},
             {u"MyWorld/region/r.0.0.mca"_s, "region"}}));
        QCOMPARE(classifyInstanceContent(QFileInfo(world_zip)),
                 InstanceContentType::World);

        // CurseForge modpack zip (must NOT be misclassified as legacy texture pack)
        const QString cf_modpack = tmp.filePath(u"BetterMC.zip"_s);
        QVERIFY(createZipWithEntries(
            cf_modpack,
            {{u"manifest.json"_s,
              R"({"manifestType":"minecraftModpack","minecraft":{"version":"1.21.1"},"files":[]})"}}));
        QCOMPARE(classifyInstanceContent(QFileInfo(cf_modpack)),
                 InstanceContentType::Modpack);

        // Modrinth .mrpack
        const QString mrpack = tmp.filePath(u"FabulouslyOptimized.mrpack"_s);
        QVERIFY(createZipWithEntries(
            mrpack, {{u"modrinth.index.json"_s, R"({"formatVersion":1})"}}));
        QVERIFY(isCandidateInstanceDrop(QFileInfo(mrpack)));
        QCOMPARE(classifyInstanceContent(QFileInfo(mrpack)),
                 InstanceContentType::Modpack);

        // Plain text file is neither a candidate nor recognized
        const QString readme = tmp.filePath(u"readme.txt"_s);
        QVERIFY(FS::writeFile(readme, "hello"));
        QVERIFY(!isCandidateInstanceDrop(QFileInfo(readme)));
        QCOMPARE(classifyInstanceContent(QFileInfo(readme)),
                 InstanceContentType::Unknown);

        // Corrupt jar should not be accepted as a valid mod
        const QString corrupt_jar = tmp.filePath(u"broken.jar"_s);
        QVERIFY(FS::writeFile(corrupt_jar, "not a zip"));
        QCOMPARE(classifyInstanceContent(QFileInfo(corrupt_jar)),
                 InstanceContentType::Unknown);
    }

    void testDirectories()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        const QString world_dir = tmp.filePath(u"SurvivalWorld"_s);
        QVERIFY(FS::writeFile(FS::pathCombine(world_dir, u"level.dat"_s),
                              "nbt"));
        QCOMPARE(classifyInstanceContent(QFileInfo(world_dir)),
                 InstanceContentType::World);

        const QString modpack_dir = tmp.filePath(u"ExportedInstance"_s);
        QVERIFY(FS::writeFile(FS::pathCombine(modpack_dir, u"instance.cfg"_s),
                              "InstanceType=OneSix\n"));
        QCOMPARE(classifyInstanceContent(QFileInfo(modpack_dir)),
                 InstanceContentType::Modpack);
    }
};

QTEST_GUILESS_MAIN(InstanceContentClassifierTest)

#include "InstanceContentClassifier_test.moc"
