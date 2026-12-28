// SPDX-License-Identifier: GPL-3.0-only

#include <QCryptographicHash>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTest>

#include <FileSystem.h>
#include <Json.h>
#include <MMCZip.h>
#include <minecraft/MinecraftInstance.h>
#include <modplatform/ModpackExportTask.h>
#include <modplatform/helpers/DownloadRecord.h>
#include <settings/INISettingsObject.h>

using namespace Qt::StringLiterals;

using namespace ModpackExport;

class ModpackExportTest : public QObject
{
    Q_OBJECT

    static Options makeOptions(const QTemporaryDir& dir, Format format)
    {
        Options options;
        options.format = format;
        options.name = u"Test Pack"_s;
        options.version = u"1.2.3"_s;
        options.instanceRoot = dir.path();
        options.gameRoot = FS::pathCombine(dir.path(), u".minecraft"_s);
        options.outputPath = FS::pathCombine(dir.path(), u"out.zip"_s);
        options.minecraftVersion = u"1.20.1"_s;
        return options;
    }

    static QString sha512(const QByteArray& data)
    {
        return QString::fromLatin1(
            QCryptographicHash::hash(data, QCryptographicHash::Sha512).toHex());
    }

    static LocalFile find(const QList<LocalFile>& files, const QString& path)
    {
        for (const auto& file : files)
        {
            if (file.path == path)
            {
                return file;
            }
        }
        return {};
    }

private Q_SLOTS:
    void canLink_data()
    {
        QTest::addColumn<QString>("path");
        QTest::addColumn<bool>("modrinth");
        QTest::addColumn<bool>("flame");

        QTest::newRow("mod") << u"mods/a.jar"_s << true << true;
        QTest::newRow("disabled mod") << u"mods/a.jar.disabled"_s << true << true;
        QTest::newRow("nested mod") << u"mods/1.20/a.jar"_s << true << false;
        QTest::newRow("resource pack") << u"resourcepacks/a.zip"_s << true << true;
        QTest::newRow("disabled resource pack")
            << u"resourcepacks/a.zip.disabled"_s << true << true;
        QTest::newRow("shader pack") << u"shaderpacks/a.zip"_s << true << false;
        QTest::newRow("config") << u"config/a.json"_s << false << false;
        QTest::newRow("other jar") << u"config/a.jar"_s << false << false;
    }
    void canLink()
    {
        QFETCH(QString, path);
        QTEST(ModpackExport::canLink(Format::Modrinth, path), "modrinth");
        QTEST(ModpackExport::canLink(Format::CurseForge, path), "flame");
    }

    void modrinthPack()
    {
        QTemporaryDir dir;
        auto options = makeOptions(dir, Format::Modrinth);
        options.fabricVersion = u"0.15.0"_s;
        options.summary = u"A summary"_s;
        options.blockedPaths = QStringList{u".minecraft/logs"_s};
        const QDir game(options.gameRoot);
        (void)FS::write(game.filePath(u"mods/known.jar.disabled"_s), "known");
        (void)FS::write(game.filePath(u"mods/unknown.jar"_s), "unknown");
        (void)FS::write(game.filePath(u"mods/.index/known.pw.toml"_s), "metadata");
        (void)FS::write(game.filePath(u"config/ünicode.txt"_s), "config");
        (void)FS::write(game.filePath(u"logs/latest.log"_s), "log");
        (void)FS::write(FS::pathCombine(dir.path(), u"instance.cfg"_s), "cfg");

        const std::atomic_bool aborted = false;
        const auto files = collectFiles(options, aborted);
        QCOMPARE(files.size(), 3);
        const QString hash = sha512("known");
        QCOMPARE(find(files, u"mods/known.jar.disabled"_s).hash, hash);
        QVERIFY(find(files, u"config/ünicode.txt"_s).hash.isEmpty());

        const QString url = u"https://cdn.modrinth.com/data/P/versions/V/k.jar"_s;
        const QJsonObject other{
            {u"hashes"_s, QJsonObject{{u"sha1"_s, u"x"_s}, {u"sha512"_s, u"x"_s}}},
            {u"url"_s, u"https://cdn.modrinth.com/other.jar"_s}};
        const QJsonObject wanted{
            {u"hashes"_s, QJsonObject{{u"sha1"_s, u"abc"_s}, {u"sha512"_s, hash}}},
            {u"url"_s, url},
            {u"size"_s, 5}};
        auto parsed = parseModrinthVersions(Json::toText(QJsonObject{
            {hash, QJsonObject{{u"project_id"_s, u"P"_s},
                               {u"files"_s, QJsonArray{other, wanted}}}}}));
        QVERIFY(parsed);
        auto remote = std::move(parsed).value();
        QCOMPARE(remote.size(), 1);
        QVERIFY(parseModrinthProjects(
            R"([{"id": "P", "server_side": "unsupported"}])", remote));

        QVERIFY(writePack(options, createManifest(options, files, remote),
                          overrides(files, remote), aborted));

        auto listed = MMCZip::listEntries(options.outputPath);
        QVERIFY(listed);
        auto entries = std::move(listed).value();
        entries.sort();
        QCOMPARE(entries, (QStringList{u"modrinth.index.json"_s,
                                       u"overrides/config/ünicode.txt"_s,
                                       u"overrides/mods/unknown.jar"_s}));

        const auto data = MMCZip::readFile(options.outputPath, u"modrinth.index.json");
        QVERIFY(data);
        const auto index = QJsonDocument::fromJson(*data).object();
        const QJsonObject expected{
            {u"formatVersion"_s, 1},
            {u"game"_s, u"minecraft"_s},
            {u"versionId"_s, u"1.2.3"_s},
            {u"name"_s, u"Test Pack"_s},
            {u"summary"_s, u"A summary"_s},
            {u"dependencies"_s,
             QJsonObject{{u"minecraft"_s, u"1.20.1"_s}, {u"fabric-loader"_s, u"0.15.0"_s}}},
            {u"files"_s,
             QJsonArray{QJsonObject{
                 {u"path"_s, u"mods/known.jar"_s},
                 {u"hashes"_s, QJsonObject{{u"sha1"_s, u"abc"_s}, {u"sha512"_s, hash}}},
                 {u"env"_s, QJsonObject{{u"client"_s, u"optional"_s},
                                     {u"server"_s, u"unsupported"_s}}},
                 {u"downloads"_s, QJsonArray{url}},
                 {u"fileSize"_s, 5}}}}};
        QCOMPARE(index, expected);
    }

    void curseForgeManifest()
    {
        QTemporaryDir dir;
        auto options = makeOptions(dir, Format::CurseForge);
        options.neoforgeVersion = u"47.1.99"_s;
        options.author = u"Someone"_s;

        // Fingerprints don't fit into a signed 32 bit integer
        const auto parsed = parseFingerprintMatches(R"({"data": {
            "exactMatches": [
                {"file": {"id": 20, "modId": 10, "fileName": "a.jar",
                          "fileFingerprint": 4000000000}},
                {"file": {"id": 21, "modId": 11, "fileName": "b.jar",
                          "isAvailable": false, "fileFingerprint": 5}}
            ]}})");
        QVERIFY(parsed);
        const auto& remote = parsed.value();
        QCOMPARE(remote.size(), 1);

        const QList<LocalFile> files{
            {u"/a"_s, u"mods/a.jar.disabled"_s, u"4000000000"_s},
            {u"/b"_s, u"mods/b.jar"_s, u"5"_s}};
        const auto bundled = overrides(files, remote);
        QCOMPARE(bundled.size(), 1);
        QCOMPARE(bundled.first().path, u"mods/b.jar"_s);

        const QJsonObject expected{
            {u"minecraft"_s,
             QJsonObject{{u"version"_s, u"1.20.1"_s},
                         {u"modLoaders"_s, QJsonArray{QJsonObject{
                                            {u"id"_s, u"neoforge-1.20.1-47.1.99"_s},
                                            {u"primary"_s, true}}}}}},
            {u"manifestType"_s, u"minecraftModpack"_s},
            {u"manifestVersion"_s, 1},
            {u"name"_s, u"Test Pack"_s},
            {u"version"_s, u"1.2.3"_s},
            {u"author"_s, u"Someone"_s},
            {u"overrides"_s, u"overrides"_s},
            {u"files"_s,
             QJsonArray{QJsonObject{
                 {u"projectID"_s, 10}, {u"fileID"_s, 20}, {u"required"_s, false}}}}};
        QCOMPARE(QJsonDocument::fromJson(createManifest(options, files, remote))
                     .object(),
                 expected);
    }

    void defaultSelection()
    {
        QTemporaryDir dir;
        auto options = makeOptions(dir, Format::Modrinth);
        const QDir game(options.gameRoot);
        (void)FS::write(game.filePath(u"saves/World/level.dat"_s), "world");
        (void)FS::write(game.filePath(u"backups/World.zip"_s), "backup");
        (void)FS::write(game.filePath(u"logs/latest.log"_s), "log");
        (void)FS::write(game.filePath(u"config/a.cfg"_s), "config");
        for (const auto& path : defaultBlockedPaths())
        {
            options.blockedPaths.append(u".minecraft/"_s + path);
        }

        const std::atomic_bool aborted = false;
        const auto files = collectFiles(options, aborted);
        QCOMPARE(files.size(), 1);
        QCOMPARE(files.first().path, u"config/a.cfg"_s);
    }

    void includedWorlds()
    {
        QTemporaryDir dir;
        auto options = makeOptions(dir, Format::Modrinth);
        const QDir game(options.gameRoot);
        (void)FS::write(game.filePath(u"saves/World/level.dat"_s), "world");
        (void)FS::write(game.filePath(u"saves/World/region/r.0.0.mca"_s),
                        "region");
        (void)FS::write(game.filePath(u"saves/World 2/level.dat"_s), "private");
        (void)FS::write(game.filePath(u"saves/.hidden/level.dat"_s), "private");
        (void)FS::write(game.filePath(u"logs/latest.log"_s), "log");

        const MinecraftInstance instance(
            std::make_shared<INISettingsObject>(dir.filePath(u"global.cfg"_s)),
            std::make_shared<INISettingsObject>(
                dir.filePath(u"instance.cfg"_s)),
            options.instanceRoot);
        QCOMPARE(QDir(instance.gameRoot()), game);
        const std::atomic_bool aborted = false;
        options.blockedPaths = defaultBlockedPaths(instance);
        QVERIFY(collectFiles(options, aborted).isEmpty());

        options.blockedPaths = defaultBlockedPaths(instance, {u"World"_s});
        QStringList paths;
        for (const auto& file : collectFiles(options, aborted))
        {
            paths.append(file.path);
        }
        paths.sort();
        QCOMPARE(paths, QStringList({u"saves/World/level.dat"_s,
                                     u"saves/World/region/r.0.0.mca"_s}));
    }

    void leaveOutDisabled()
    {
        QTemporaryDir dir;
        auto options = makeOptions(dir, Format::Modrinth);
        const QDir game(options.gameRoot);
        const QStringList disabled{u"mods/a.jar.disabled"_s,
                                   u"resourcepacks/a.zip.disabled"_s};
        // Not disabled by the launcher
        const QStringList others{u"mods/b.jar"_s, u"config/a.json.disabled"_s};
        for (const auto& path : disabled + others)
        {
            (void)FS::write(game.filePath(path), path.toUtf8());
        }

        const std::atomic_bool aborted = false;
        const auto all = collectFiles(options, aborted);
        QCOMPARE(all.size(), 4);
        for (const auto& entry : reviewEntries(all, {}))
        {
            QCOMPARE(entry.disabled, entry.path != "mods/b.jar"_L1);
            QVERIFY(!entry.path.endsWith(".disabled"_L1));
        }

        options.includeDisabled = false;
        const auto files = collectFiles(options, aborted);
        QCOMPARE(files.size(), 2);
        for (const auto& path : others)
        {
            QCOMPARE(find(files, path).path, path);
        }
    }

    void downloadRecord()
    {
        QCOMPARE(DownloadRecord::cleanUrl(u"https://me:pw@a.b/c d.zip"_s),
                 u"https://a.b/c%20d.zip"_s);
        QVERIFY(DownloadRecord::cleanUrl(u"file:///home/me/a.zip"_s).isEmpty());

        // An older version of the pack: one mod gets updated, one stays (but
        // was disabled by the user), one is gone
        QTemporaryDir old_dir;
        const QDir old_root(old_dir.path());
        DownloadRecord::Record old;
        old.archives = QStringList{u"https://a.b/1.mrpack"_s};
        for (const auto& name : {u"updated"_s, u"kept"_s, u"gone"_s})
        {
            const QString path = u".minecraft/mods/%1.jar"_s.arg(name);
            (void)FS::write(old_root.filePath(path), name.toUtf8());
            old.files[path].url = u"https://github.com/old/"_s + name;
        }
        QVERIFY(DownloadRecord::write(old_dir.path(), old));
        QVERIFY(QFile::remove(old_root.filePath(u".minecraft/mods/gone.jar"_s)));
        const auto kept = old_root.filePath(u".minecraft/mods/kept.jar"_s);
        QVERIFY(QFile::rename(kept, kept + u".disabled"_s));

        QTemporaryDir dir;
        const QDir root(dir.path());
        DownloadRecord::Record record;
        record.archives = QStringList{u"https://a.b/2.mrpack"_s};
        const QString updated = u".minecraft/mods/updated.jar"_s;
        (void)FS::write(root.filePath(updated), "new");
        record.files[updated].url = u"https://github.com/new/updated"_s;
        record.files[updated].flameProjectId = 10;
        record.files[updated].flameFileId = 20;
        record.files[".minecraft/mods/missing.jar"_L1].url = u"https://a.b/m"_s;
        QVERIFY(DownloadRecord::write(dir.path(), record, old_dir.path()));

        const auto loaded = DownloadRecord::load(dir.path());
        QCOMPARE(loaded.archives, record.archives);
        QCOMPARE(loaded.files.keys(),
                 (QStringList{u".minecraft/mods/kept.jar"_s, updated}));
        const auto file = loaded.files[updated];
        QCOMPARE(file.url, u"https://github.com/new/updated"_s);
        QCOMPARE(file.sha512, sha512("new"));
        QCOMPARE(file.size, 3);
        QCOMPARE(file.flameProjectId, 10);
        QCOMPARE(file.flameFileId, 20);
    }

    void exportUsesDownloadRecord()
    {
        QTemporaryDir dir;
        const auto options = makeOptions(dir, Format::Modrinth);
        const QDir game(options.gameRoot);
        DownloadRecord::Record record;
        const QList<std::pair<QString, QString>> mods{
            {u"github"_s, u"https://github.com/a/b/releases/download/1/g.jar"_s},
            {u"changed"_s, u"https://github.com/a/b/releases/download/1/c.jar"_s},
            {u"elsewhere"_s, u"https://example.com/e.jar"_s}};
        for (const auto& [name, url] : mods)
        {
            (void)FS::write(game.filePath(u"mods/"_s + name + u".jar"_s), name.toUtf8());
            record.files[".minecraft/mods/"_L1 + name + u".jar"_s].url = url;
        }
        QVERIFY(DownloadRecord::write(dir.path(), record));
        (void)FS::write(game.filePath(u"mods/changed.jar"_s), "edited by the user");

        const std::atomic_bool aborted = false;
        const auto files = collectFiles(options, aborted);
        RemoteFiles remote;
        addRecordedFiles(files, remote);
        QCOMPARE(remote.size(), 1);
        const auto file = remote.value(sha512("github"));
        QCOMPARE(file.url, mods.first().second);
        QCOMPARE(file.size, 6);
        QCOMPARE(file.sha1,
                 QString::fromLatin1(
                     QCryptographicHash::hash("github", QCryptographicHash::Sha1)
                         .toHex()));
        QCOMPARE(overrides(files, remote).size(), 2);

        // One is found on Modrinth now, one linked by the record, one neither
        RemoteFile hosted;
        hosted.projectId = u"P"_s;
        hosted.title = u"Elsewhere"_s;
        remote.insert(sha512("elsewhere"), hosted);
        QMap<QString, ReviewEntry> entries;
        for (const auto& entry : reviewEntries(files, remote))
        {
            entries.insert(entry.path, entry);
        }
        using Source = ReviewEntry::Source;
        QCOMPARE(entries.size(), 3);
        QVERIFY(entries["mods/github.jar"_L1].source == Source::Recorded);
        QCOMPARE(entries["mods/github.jar"_L1].title, u"github.com"_s);
        QVERIFY(entries["mods/changed.jar"_L1].source == Source::Bundled);
        QVERIFY(entries["mods/elsewhere.jar"_L1].source == Source::Platform);
        QCOMPARE(entries["mods/elsewhere.jar"_L1].title, u"Elsewhere"_s);
        QCOMPARE(entries["mods/elsewhere.jar"_L1].size, 9);
        QCOMPARE(entries["mods/elsewhere.jar"_L1].pageUrl,
                 u"https://modrinth.com/project/P"_s);
    }

    // A failed export must not touch an older pack at the same place
    void failedWriteKeepsOldPack()
    {
        QTemporaryDir dir;
        const auto options = makeOptions(dir, Format::Modrinth);
        (void)FS::write(options.outputPath, "old");

        const std::atomic_bool aborted = false;
        const QList<LocalFile> missing{
            {FS::pathCombine(dir.path(), u"missing"_s), u"missing"_s, {}}};
        QVERIFY(!writePack(options, "{}", missing, aborted));
        QCOMPARE(FS::read(options.outputPath).value(), QByteArray("old"));
        QVERIFY(!QFile::exists(options.outputPath + u".part"_s));
    }
};

QTEST_GUILESS_MAIN(ModpackExportTest)

#include "ModpackExport_test.moc"
