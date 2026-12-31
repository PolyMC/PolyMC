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
#include <QTemporaryDir>
#include <QTest>

#include "FileSystem.h"
#include "NBT.h"
#include "minecraft/ServersFile.h"

using namespace Qt::StringLiterals;

class ServersFileTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void loadMissingFileReturnsEmpty()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const QString path = ServersFile::pathForGameRoot(dir.path());
        const auto res = ServersFile::load(path);
        QVERIFY(bool(res));
        QVERIFY(res.value().m_servers.isEmpty());
    }

    void roundTripPreservesUnknownNbtData()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = ServersFile::pathForGameRoot(dir.path());

        NBT::Compound root;
        root.set("customRootInt", NBT::Tag::makeInt(42));
        root.set("customRootString", NBT::Tag::makeString(u"keep-me"_s));

        NBT::Compound nested;
        nested.set("flag", NBT::Tag::makeByte(1));
        nested.set("label", NBT::Tag::makeString(u"nested-val"_s));
        root.set("customRootCompound", NBT::Tag::makeCompound(std::move(nested)));

        NBT::List servers_list;

        NBT::Compound server_one;
        server_one.set("name", NBT::Tag::makeString(u"Alpha"_s));
        server_one.set("ip", NBT::Tag::makeString(u"alpha.example.com"_s));
        server_one.set("acceptTextures", NBT::Tag::makeByte(1));
        server_one.set("hidden", NBT::Tag::makeByte(1));
        server_one.set("preventsChatReports", NBT::Tag::makeByte(1));
        NBT::List custom_list;
        custom_list.append(NBT::Tag::makeString(u"tag-a"_s));
        custom_list.append(NBT::Tag::makeString(u"tag-b"_s));
        server_one.set("modTags", NBT::Tag::makeList(std::move(custom_list)));
        servers_list.append(NBT::Tag::makeCompound(std::move(server_one)));

        NBT::Compound server_two;
        server_two.set("name", NBT::Tag::makeString(u"Beta"_s));
        server_two.set("ip", NBT::Tag::makeString(u"beta.example.com:25566"_s));
        server_two.set("acceptTextures", NBT::Tag::makeByte(0));
        server_two.set("customScore", NBT::Tag::makeLong(9001));
        servers_list.append(NBT::Tag::makeCompound(std::move(server_two)));

        root.set("servers", NBT::Tag::makeList(std::move(servers_list)));

        const auto serialized = NBT::serialize(root);
        QVERIFY(bool(serialized));
        QVERIFY(bool(FS::write(path, serialized.value())));

        auto loaded_res = ServersFile::load(path);
        QVERIFY(bool(loaded_res));
        auto file = std::move(loaded_res).value();
        QCOMPARE(file.m_servers.size(), 2);
        QCOMPARE(file.m_servers[0].m_name, u"Alpha"_s);
        QCOMPARE(file.m_servers[0].m_address, u"alpha.example.com"_s);
        QCOMPARE(file.m_servers[0].m_accepts_textures,
                 ServerEntry::AcceptsTextures::ALWAYS);
        QCOMPARE(file.m_servers[1].m_name, u"Beta"_s);
        QCOMPARE(file.m_servers[1].m_address, u"beta.example.com:25566"_s);
        QCOMPARE(file.m_servers[1].m_accepts_textures,
                 ServerEntry::AcceptsTextures::NEVER);

        // Add a third server, remove the second, reset acceptTextures on first
        file.m_servers[0].m_accepts_textures = ServerEntry::AcceptsTextures::ASK;
        file.m_servers.removeAt(1);
        file.m_servers.append(ServerEntry(u"Gamma"_s, u"gamma.example.com"_s));

        const auto save_res = ServersFile::save(path, file);
        QVERIFY2(bool(save_res),
                 qPrintable(save_res ? QString() : save_res.error()));

        // Inspect raw NBT on disk to verify unknown tags survived
        const auto raw_bytes = FS::read(path);
        QVERIFY(bool(raw_bytes));
        const auto parsed = NBT::parse(raw_bytes.value());
        QVERIFY(bool(parsed));

        const auto& saved_root = parsed.value().m_compound;
        const auto* root_int = saved_root.find("customRootInt", NBT::TagType::Int);
        QVERIFY(root_int != nullptr);
        QCOMPARE(root_int->asInt(), 42);

        const auto* root_str =
            saved_root.find("customRootString", NBT::TagType::String);
        QVERIFY(root_str != nullptr);
        QCOMPARE(root_str->asString(), u"keep-me"_s);

        const auto* root_nested =
            saved_root.find("customRootCompound", NBT::TagType::Compound);
        QVERIFY(root_nested != nullptr);
        QVERIFY(root_nested->asCompound() != nullptr);
        const auto* nested_label =
            root_nested->asCompound()->find("label", NBT::TagType::String);
        QVERIFY(nested_label != nullptr);
        QCOMPARE(nested_label->asString(), u"nested-val"_s);

        const auto* saved_servers =
            saved_root.find("servers", NBT::TagType::List);
        QVERIFY(saved_servers != nullptr);
        QVERIFY(saved_servers->asList() != nullptr);
        QCOMPARE(saved_servers->asList()->m_elements.size(), size_t{2});

        const auto* first = saved_servers->asList()->m_elements[0].asCompound();
        QVERIFY(first != nullptr);
        QCOMPARE(first->find("name", NBT::TagType::String)->asString(),
                 u"Alpha"_s);
        // Setting ASK removed acceptTextures
        QCOMPARE(first->find("acceptTextures"), nullptr);
        // Unknown per-server tags survived intact
        const auto* hidden = first->find("hidden", NBT::TagType::Byte);
        QVERIFY(hidden != nullptr);
        QCOMPARE(hidden->asByte(), int8_t{1});
        const auto* reports =
            first->find("preventsChatReports", NBT::TagType::Byte);
        QVERIFY(reports != nullptr);
        QCOMPARE(reports->asByte(), int8_t{1});
        const auto* mod_tags = first->find("modTags", NBT::TagType::List);
        QVERIFY(mod_tags != nullptr);
        QVERIFY(mod_tags->asList() != nullptr);
        QCOMPARE(mod_tags->asList()->m_elements.size(), size_t{2});
        QCOMPARE(mod_tags->asList()->m_elements[0].asString(), u"tag-a"_s);
        QCOMPARE(mod_tags->asList()->m_elements[1].asString(), u"tag-b"_s);

        const auto* second = saved_servers->asList()->m_elements[1].asCompound();
        QVERIFY(second != nullptr);
        QCOMPARE(second->find("name", NBT::TagType::String)->asString(),
                 u"Gamma"_s);
        QCOMPARE(second->find("ip", NBT::TagType::String)->asString(),
                 u"gamma.example.com"_s);
    }

    void loadCorruptFileReturnsError()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = ServersFile::pathForGameRoot(dir.path());
        QVERIFY(bool(FS::write(path, QByteArray("not valid nbt"))));

        const auto res = ServersFile::load(path);
        QVERIFY(!bool(res));
    }

    void preserveUntouchedNameAndIpBytesAndEmoji()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = ServersFile::pathForGameRoot(dir.path());

        const QByteArray raw_name("  Java \xED\xA0\xBD\xED\xB8\x80  ", 15);
        const QByteArray raw_ip("play.example.com ", 17);

        NBT::Compound root;
        NBT::List servers_list;
        NBT::Compound existing;
        existing.set("name", NBT::Tag::makeString(raw_name));
        existing.set("ip", NBT::Tag::makeString(raw_ip));
        servers_list.append(NBT::Tag::makeCompound(std::move(existing)));
        root.set("servers", NBT::Tag::makeList(std::move(servers_list)));

        const auto serialized = NBT::serialize(root);
        QVERIFY(bool(serialized));
        QVERIFY(bool(FS::write(path, serialized.value())));

        auto loaded = ServersFile::load(path);
        QVERIFY(bool(loaded));
        auto file = std::move(loaded).value();
        QCOMPARE(file.m_servers.size(), 1);
        QCOMPARE(file.m_servers[0].m_name, u"  Java \U0001F600  "_s);

        // Add another server with an emoji name; first server is untouched.
        file.m_servers.append(
            ServerEntry(u"New \U0001F680"_s, u"new.example.com"_s));
        QVERIFY(bool(ServersFile::save(path, file)));

        const auto raw_bytes = FS::read(path);
        QVERIFY(bool(raw_bytes));
        const auto parsed = NBT::parse(raw_bytes.value());
        QVERIFY(bool(parsed));
        const auto* saved_servers =
            parsed.value().m_compound.find("servers", NBT::TagType::List);
        QVERIFY(saved_servers != nullptr && saved_servers->asList() != nullptr);
        QCOMPARE(saved_servers->asList()->m_elements.size(), size_t{2});

        const auto* first = saved_servers->asList()->m_elements[0].asCompound();
        QVERIFY(first != nullptr);
        QCOMPARE(first->find("name", NBT::TagType::String)->asBytes(),
                 raw_name);
        QCOMPARE(first->find("ip", NBT::TagType::String)->asBytes(), raw_ip);

        const auto* second =
            saved_servers->asList()->m_elements[1].asCompound();
        QVERIFY(second != nullptr);
        const QByteArray expected_rocket("New \xED\xA0\xBD\xED\xBA\x80", 10);
        QCOMPARE(second->find("name", NBT::TagType::String)->asBytes(),
                 expected_rocket);
        QCOMPARE(second->find("name", NBT::TagType::String)->asString(),
                 u"New \U0001F680"_s);

        // Editing name/ip writes the updated trimmed values.
        file.m_servers[0].m_name = u"Renamed"_s;
        file.m_servers[0].m_address = u"renamed.example.com"_s;
        QVERIFY(bool(ServersFile::save(path, file)));
        auto reloaded = ServersFile::load(path);
        QVERIFY(bool(reloaded));
        QCOMPARE(reloaded.value().m_servers[0].m_name, u"Renamed"_s);
        QCOMPARE(reloaded.value().m_servers[0].m_address,
                 u"renamed.example.com"_s);
    }
};

QTEST_GUILESS_MAIN(ServersFileTest)

#include "ServersFile_test.moc"
