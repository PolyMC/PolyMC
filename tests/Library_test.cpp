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

#include <QTest>
#include <QCryptographicHash>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>

#include <memory>
#include <utility>

#include <minecraft/MojangVersionFormat.h>
#include <minecraft/Library.h>
#include <net/HttpMetaCache.h>
#include <net/NetAction.h>
#include <FileSystem.h>
#include <ProblemProvider.h>
#include <RuntimeContext.h>

using namespace Qt::StringLiterals;

class LibraryTest : public QObject
{
    Q_OBJECT
private:
    LibraryPtr readMojangJson(const QString path)
    {
        QFile jsonFile(path);
        if (!jsonFile.open(QIODevice::ReadOnly))
        {
            qFatal("Couldn't open %s", qPrintable(path));
        }
        auto data = jsonFile.readAll();
        jsonFile.close();
        ProblemContainer problems;
        auto res = MojangVersionFormat::libraryFromJson(
            problems, QJsonDocument::fromJson(data).object(), path);
        if (!res)
        {
            qFatal("%s", qPrintable(res.error()));
        }
        return std::move(res).value();
    }
    // get absolute path to expected storage, assuming default cache prefix
    QStringList getStorage(QString relative)
    {
        return {FS::pathCombine(cache->getBasePath(u"libraries"_s), relative)};
    }

    RuntimeContext dummyContext(QString system = u"linux"_s, QString arch = u"64"_s,
                                QString realArch = u"amd64"_s)
    {
        RuntimeContext r;
        r.javaArchitecture = arch;
        r.javaRealArchitecture = realArch;
        r.system = system;
        return r;
    }
private Q_SLOTS:
    void initTestCase()
    {
        cache.reset(new HttpMetaCache());
        cache->addBase(u"libraries"_s, QDir(u"libraries"_s).absolutePath());
    }
    void test_legacy()
    {
        RuntimeContext r = dummyContext();
        Library test(u"test.package:testname:testversion"_s);
        QCOMPARE(test.artifactPrefix(), u"test.package:testname"_s);
        QCOMPARE(test.isNative(), false);

        QStringList jar, native, native32, native64;
        test.getApplicableFiles(r, jar, native, native32, native64, QString());
        QCOMPARE(
            jar,
            getStorage(
                u"test/package/testname/testversion/testname-testversion.jar"_s));
        QCOMPARE(native, {});
        QCOMPARE(native32, {});
        QCOMPARE(native64, {});
    }
    void test_legacy_url()
    {
        RuntimeContext r = dummyContext();
        QStringList failedFiles;
        Library test(u"test.package:testname:testversion"_s);
        test.setRepositoryURL(u"file://foo/bar"_s);
        auto downloads =
            test.getDownloads(r, cache.get(), failedFiles, QString());
        QCOMPARE(downloads.size(), 1);
        QCOMPARE(failedFiles, {});
        NetAction* dl = downloads[0].get();
        QCOMPARE(dl->url(), QUrl(u"file://foo/bar/test/package/testname/"
                                 "testversion/testname-testversion.jar"_s));
    }
    void test_legacy_url_local_broken()
    {
        RuntimeContext r = dummyContext();
        Library test(u"test.package:testname:testversion"_s);
        QCOMPARE(test.isNative(), false);
        QStringList failedFiles;
        test.setHint(u"local"_s);
        auto downloads =
            test.getDownloads(r, cache.get(), failedFiles, QString());
        QCOMPARE(downloads.size(), 0);
        QCOMPARE(failedFiles, {u"testname-testversion.jar"_s});
    }
    void test_legacy_url_local_override()
    {
        RuntimeContext r = dummyContext();
        Library test(u"com.paulscode:codecwav:20101023"_s);
        QCOMPARE(test.isNative(), false);
        QStringList failedFiles;
        test.setHint(u"local"_s);
        auto downloads = test.getDownloads(r, cache.get(), failedFiles,
                                           QFINDTESTDATA("testdata/MojangVersionFormat"));
        QCOMPARE(downloads.size(), 0);
        qDebug() << failedFiles;
        QCOMPARE(failedFiles.size(), 0);

        QStringList jar, native, native32, native64;
        test.getApplicableFiles(r, jar, native, native32, native64,
                                QFINDTESTDATA("testdata/MojangVersionFormat"));
        QCOMPARE(
            jar,
            {QFileInfo(QFINDTESTDATA("testdata/MojangVersionFormat/codecwav-20101023.jar"))
                 .absoluteFilePath()});
        QCOMPARE(native, {});
        QCOMPARE(native32, {});
        QCOMPARE(native64, {});
    }
    void test_legacy_native()
    {
        RuntimeContext r = dummyContext();
        Library test(u"test.package:testname:testversion"_s);
        test.m_nativeClassifiers[u"linux"_s] = u"linux"_s;
        QCOMPARE(test.isNative(), true);
        test.setRepositoryURL(u"file://foo/bar"_s);
        {
            QStringList jar, native, native32, native64;
            test.getApplicableFiles(r, jar, native, native32, native64,
                                    QString());
            QCOMPARE(jar, {});
            QCOMPARE(native, getStorage(u"test/package/testname/testversion/"
                                        "testname-testversion-linux.jar"_s));
            QCOMPARE(native32, {});
            QCOMPARE(native64, {});
            QStringList failedFiles;
            auto dls =
                test.getDownloads(r, cache.get(), failedFiles, QString());
            QCOMPARE(dls.size(), 1);
            QCOMPARE(failedFiles, {});
            auto* dl = dls[0].get();
            QCOMPARE(dl->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-linux.jar"_s));
        }
    }
    void test_legacy_native_arch()
    {
        RuntimeContext r = dummyContext();
        Library test(u"test.package:testname:testversion"_s);
        test.m_nativeClassifiers[u"linux"_s] = u"linux-${arch}"_s;
        test.m_nativeClassifiers[u"osx"_s] = u"osx-${arch}"_s;
        test.m_nativeClassifiers[u"windows"_s] = u"windows-${arch}"_s;
        QCOMPARE(test.isNative(), true);
        test.setRepositoryURL(u"file://foo/bar"_s);
        {
            QStringList jar, native, native32, native64;
            test.getApplicableFiles(r, jar, native, native32, native64,
                                    QString());
            QCOMPARE(jar, {});
            QCOMPARE(native, {});
            QCOMPARE(native32, getStorage(u"test/package/testname/testversion/"
                                          "testname-testversion-linux-32.jar"_s));
            QCOMPARE(native64, getStorage(u"test/package/testname/testversion/"
                                          "testname-testversion-linux-64.jar"_s));
            QStringList failedFiles;
            auto dls =
                test.getDownloads(r, cache.get(), failedFiles, QString());
            QCOMPARE(dls.size(), 2);
            QCOMPARE(failedFiles, {});
            QCOMPARE(dls[0]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-linux-32.jar"_s));
            QCOMPARE(dls[1]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-linux-64.jar"_s));
        }
        r.system = u"windows"_s;
        {
            QStringList jar, native, native32, native64;
            test.getApplicableFiles(r, jar, native, native32, native64,
                                    QString());
            QCOMPARE(jar, {});
            QCOMPARE(native, {});
            QCOMPARE(native32,
                     getStorage(u"test/package/testname/testversion/"
                                "testname-testversion-windows-32.jar"_s));
            QCOMPARE(native64,
                     getStorage(u"test/package/testname/testversion/"
                                "testname-testversion-windows-64.jar"_s));
            QStringList failedFiles;
            auto dls =
                test.getDownloads(r, cache.get(), failedFiles, QString());
            QCOMPARE(dls.size(), 2);
            QCOMPARE(failedFiles, {});
            QCOMPARE(dls[0]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-windows-32.jar"_s));
            QCOMPARE(dls[1]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-windows-64.jar"_s));
        }
        r.system = u"osx"_s;
        {
            QStringList jar, native, native32, native64;
            test.getApplicableFiles(r, jar, native, native32, native64,
                                    QString());
            QCOMPARE(jar, {});
            QCOMPARE(native, {});
            QCOMPARE(native32, getStorage(u"test/package/testname/testversion/"
                                          "testname-testversion-osx-32.jar"_s));
            QCOMPARE(native64, getStorage(u"test/package/testname/testversion/"
                                          "testname-testversion-osx-64.jar"_s));
            QStringList failedFiles;
            auto dls =
                test.getDownloads(r, cache.get(), failedFiles, QString());
            QCOMPARE(dls.size(), 2);
            QCOMPARE(failedFiles, {});
            QCOMPARE(dls[0]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-osx-32.jar"_s));
            QCOMPARE(dls[1]->url(),
                     QUrl(u"file://foo/bar/test/package/testname/testversion/"
                          "testname-testversion-osx-64.jar"_s));
        }
    }
    void test_legacy_native_arch_local_override()
    {
        RuntimeContext r = dummyContext();
        Library test(u"test.package:testname:testversion"_s);
        test.m_nativeClassifiers[u"linux"_s] = u"linux-${arch}"_s;
        test.setHint(u"local"_s);
        QCOMPARE(test.isNative(), true);
        test.setRepositoryURL(u"file://foo/bar"_s);
        {
            QStringList jar, native, native32, native64;
            test.getApplicableFiles(r, jar, native, native32, native64,
                                    QFINDTESTDATA("testdata/MojangVersionFormat"));
            QCOMPARE(jar, {});
            QCOMPARE(native, {});
            QCOMPARE(
                native32,
                {QFileInfo(
                     QFINDTESTDATA(
                         "testdata/MojangVersionFormat/testname-testversion-linux-32.jar"))
                     .absoluteFilePath()});
            QCOMPARE(native64, {QFileInfo(QFINDTESTDATA("testdata/MojangVersionFormat") +
                                          u"/testname-testversion-linux-64.jar"_s)
                                    .absoluteFilePath()});
            QStringList failedFiles;
            auto dls = test.getDownloads(r, cache.get(), failedFiles,
                                         QFINDTESTDATA("testdata/MojangVersionFormat"));
            QCOMPARE(dls.size(), 0);
            QCOMPARE(failedFiles,
                     {QFileInfo(QFINDTESTDATA("testdata/MojangVersionFormat") +
                                u"/testname-testversion-linux-64.jar"_s)
                          .absoluteFilePath()});
        }
    }
    void test_onenine()
    {
        RuntimeContext r = dummyContext(u"osx"_s);
        auto test =
            readMojangJson(QFINDTESTDATA("testdata/MojangVersionFormat/lib-simple.json"));
        {
            QStringList jar, native, native32, native64;
            test->getApplicableFiles(r, jar, native, native32, native64,
                                     QString());
            QCOMPARE(
                jar,
                getStorage(
                    u"com/paulscode/codecwav/20101023/codecwav-20101023.jar"_s));
            QCOMPARE(native, {});
            QCOMPARE(native32, {});
            QCOMPARE(native64, {});
        }
        r.system = u"linux"_s;
        {
            QStringList failedFiles;
            auto dls =
                test->getDownloads(r, cache.get(), failedFiles, QString());
            QCOMPARE(dls.size(), 1);
            QCOMPARE(failedFiles, {});
            QCOMPARE(dls[0]->url(),
                     QUrl(u"https://libraries.minecraft.net/com/paulscode/"
                          "codecwav/20101023/codecwav-20101023.jar"_s));
        }
    }
    void test_onenine_local_override()
    {
        RuntimeContext r = dummyContext(u"osx"_s);
        auto test =
            readMojangJson(QFINDTESTDATA("testdata/MojangVersionFormat/lib-simple.json"));
        test->setHint(u"local"_s);
        {
            QStringList jar, native, native32, native64;
            test->getApplicableFiles(r, jar, native, native32, native64,
                                     QFINDTESTDATA("testdata/MojangVersionFormat"));
            QCOMPARE(jar,
                     {QFileInfo(QFINDTESTDATA(
                                    "testdata/MojangVersionFormat/codecwav-20101023.jar"))
                          .absoluteFilePath()});
            QCOMPARE(native, {});
            QCOMPARE(native32, {});
            QCOMPARE(native64, {});
        }
        r.system = u"linux"_s;
        {
            QStringList failedFiles;
            auto dls = test->getDownloads(r, cache.get(), failedFiles,
                                          QFINDTESTDATA("testdata/MojangVersionFormat"));
            QCOMPARE(dls.size(), 0);
            QCOMPARE(failedFiles, {});
        }
    }
    void test_onenine_native()
    {
        RuntimeContext r = dummyContext(u"osx"_s);
        auto test =
            readMojangJson(QFINDTESTDATA("testdata/MojangVersionFormat/lib-native.json"));
        QStringList jar, native, native32, native64;
        test->getApplicableFiles(r, jar, native, native32, native64, QString());
        QCOMPARE(jar, QStringList());
        QCOMPARE(native,
                 getStorage(
                     u"org/lwjgl/lwjgl/lwjgl-platform/2.9.4-nightly-20150209/"
                     "lwjgl-platform-2.9.4-nightly-20150209-natives-osx.jar"_s));
        QCOMPARE(native32, {});
        QCOMPARE(native64, {});
        QStringList failedFiles;
        auto dls = test->getDownloads(r, cache.get(), failedFiles, QString());
        QCOMPARE(dls.size(), 1);
        QCOMPARE(failedFiles, {});
        QCOMPARE(dls[0]->url(),
                 QUrl(u"https://libraries.minecraft.net/org/lwjgl/lwjgl/"
                      "lwjgl-platform/2.9.4-nightly-20150209/"
                      "lwjgl-platform-2.9.4-nightly-20150209-natives-osx.jar"_s));
    }
    void test_onenine_native_arch()
    {
        RuntimeContext r = dummyContext(u"windows"_s);
        auto test = readMojangJson(
            QFINDTESTDATA("testdata/MojangVersionFormat/lib-native-arch.json"));
        QStringList jar, native, native32, native64;
        test->getApplicableFiles(r, jar, native, native32, native64, QString());
        QCOMPARE(jar, {});
        QCOMPARE(native, {});
        QCOMPARE(native32,
                 getStorage(u"tv/twitch/twitch-platform/5.16/"
                            "twitch-platform-5.16-natives-windows-32.jar"_s));
        QCOMPARE(native64,
                 getStorage(u"tv/twitch/twitch-platform/5.16/"
                            "twitch-platform-5.16-natives-windows-64.jar"_s));
        QStringList failedFiles;
        auto dls = test->getDownloads(r, cache.get(), failedFiles, QString());
        QCOMPARE(dls.size(), 2);
        QCOMPARE(failedFiles, {});
        QCOMPARE(
            dls[0]->url(),
            QUrl(u"https://libraries.minecraft.net/tv/twitch/twitch-platform/"
                 "5.16/twitch-platform-5.16-natives-windows-32.jar"_s));
        QCOMPARE(
            dls[1]->url(),
            QUrl(u"https://libraries.minecraft.net/tv/twitch/twitch-platform/"
                 "5.16/twitch-platform-5.16-natives-windows-64.jar"_s));
    }

    void test_runtime_context_arch_mapping()
    {
        const RuntimeContext amd64_ctx =
            dummyContext(u"linux"_s, u"64"_s, u"amd64"_s);
        QCOMPARE(amd64_ctx.mappedJavaRealArchitecture(), u"x86_64"_s);
        QCOMPARE(amd64_ctx.getClassifier(), u"linux-x86_64"_s);
        QVERIFY(amd64_ctx.isLegacyArch());
        QVERIFY(amd64_ctx.classifierMatches(u"linux-x86_64"_s));
        QVERIFY(amd64_ctx.classifierMatches(u"linux"_s));

        const RuntimeContext i386_ctx =
            dummyContext(u"windows"_s, u"32"_s, u"i386"_s);
        QCOMPARE(i386_ctx.mappedJavaRealArchitecture(), u"x86"_s);
        QCOMPARE(i386_ctx.getClassifier(), u"windows-x86"_s);
        QVERIFY(i386_ctx.isLegacyArch());

        const RuntimeContext i686_ctx =
            dummyContext(u"linux"_s, u"32"_s, u"i686"_s);
        QCOMPARE(i686_ctx.mappedJavaRealArchitecture(), u"x86"_s);
        QVERIFY(i686_ctx.isLegacyArch());

        const RuntimeContext arm64_ctx =
            dummyContext(u"osx"_s, u"64"_s, u"aarch64"_s);
        QCOMPARE(arm64_ctx.mappedJavaRealArchitecture(), u"arm64"_s);
        QCOMPARE(arm64_ctx.getClassifier(), u"osx-arm64"_s);
        QVERIFY(!arm64_ctx.isLegacyArch());
        QVERIFY(arm64_ctx.classifierMatches(u"osx-arm64"_s));
        QVERIFY(!arm64_ctx.classifierMatches(u"osx"_s));

        const RuntimeContext arm_ctx =
            dummyContext(u"linux"_s, u"32"_s, u"arm"_s);
        QCOMPARE(arm_ctx.mappedJavaRealArchitecture(), u"arm32"_s);
        QVERIFY(!arm_ctx.isLegacyArch());

        const RuntimeContext armhf_ctx =
            dummyContext(u"linux"_s, u"32"_s, u"armhf"_s);
        QCOMPARE(armhf_ctx.mappedJavaRealArchitecture(), u"arm32"_s);
        QCOMPARE(armhf_ctx.getClassifier(), u"linux-arm32"_s);
    }

    void test_local_sha1_skip_without_metacache()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());

        HttpMetaCache local_cache;
        local_cache.addBase(u"libraries"_s, tmp.path());

        const QByteArray payload = QByteArrayLiteral("valid-library-jar-bytes");
        const QString expected_sha1 = QString::fromLatin1(
            QCryptographicHash::hash(payload, QCryptographicHash::Sha1).toHex());

        auto dl_info = std::make_shared<MojangDownloadInfo>();
        dl_info->url =
            u"https://libraries.minecraft.net/com/example/offline/1.0/offline-1.0.jar"_s;
        dl_info->sha1 = expected_sha1;
        dl_info->size = payload.size();

        auto lib_info = std::make_shared<MojangLibraryDownloadInfo>(dl_info);
        Library lib(u"com.example:offline:1.0"_s);
        lib.setMojangDownloadInfo(lib_info);

        const RuntimeContext ctx = dummyContext();
        QStringList failed_files;

        // Missing file -> must schedule download.
        auto missing_dls =
            lib.getDownloads(ctx, &local_cache, failed_files, QString());
        QCOMPARE(missing_dls.size(), 1);
        QVERIFY(failed_files.isEmpty());

        const QString lib_path = FS::pathCombine(
            tmp.path(), u"com/example/offline/1.0/offline-1.0.jar"_s);
        QVERIFY(FS::ensureFilePathExists(lib_path));

        // Corrupted file on disk -> must still schedule download.
        {
            QFile bad_file(lib_path);
            QVERIFY(bad_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            bad_file.write("corrupted-bytes");
        }
        auto bad_dls =
            lib.getDownloads(ctx, &local_cache, failed_files, QString());
        QCOMPARE(bad_dls.size(), 1);
        QVERIFY(failed_files.isEmpty());

        // Intact file matching SHA-1 without a metacache entry -> must skip
        // downloading so air-gapped offline launches keep working.
        {
            QFile good_file(lib_path);
            QVERIFY(good_file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            good_file.write(payload);
        }
        auto good_dls =
            lib.getDownloads(ctx, &local_cache, failed_files, QString());
        QCOMPARE(good_dls.size(), 0);
        QVERIFY(failed_files.isEmpty());
    }

private:
    std::unique_ptr<HttpMetaCache> cache;
};

QTEST_GUILESS_MAIN(LibraryTest)

#include "Library_test.moc"
