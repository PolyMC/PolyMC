// SPDX-License-Identifier: GPL-3.0-only

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include "ModDownloadTask.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ModIndex.h"
#include "modplatform/flame/PackManifest.h"
#include "net/ChecksumValidator.h"
#include "tasks/SequentialTask.h"

using namespace Qt::StringLiterals;

namespace
{

class FailingTask : public Task
{
    Q_OBJECT

public:
    explicit FailingTask(QString reason, QObject* parent = nullptr)
        : Task(parent), m_reason(std::move(reason))
    {
    }

protected:
    void executeTask() override
    {
        emitFailed(m_reason);
    }

private:
    QString m_reason;
};

class LocalHttpServer : public QObject
{
    Q_OBJECT

public:
    explicit LocalHttpServer(QByteArray payload, QObject* parent = nullptr)
        : QObject(parent), m_payload(std::move(payload))
    {
        connect(&m_server, &QTcpServer::newConnection, this,
                &LocalHttpServer::onNewConnection);
    }

    bool start()
    {
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QUrl url(const QString& path) const
    {
        return QUrl(u"http://127.0.0.1:%1%2"_s.arg(m_server.serverPort())
                        .arg(path));
    }

    int requestCount() const noexcept
    {
        return m_requests;
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* socket = m_server.nextPendingConnection())
        {
            connect(socket, &QTcpSocket::readyRead, this,
                    &LocalHttpServer::onReadyRead);
            connect(socket, &QTcpSocket::disconnected, this,
                    &LocalHttpServer::onDisconnected);
        }
    }

    void onReadyRead()
    {
        auto* socket = qobject_cast<QTcpSocket*>(sender());
        if (socket == nullptr)
        {
            return;
        }
        QByteArray& buffer = m_buffers[socket];
        buffer.append(socket->readAll());
        if (!buffer.contains("\r\n\r\n"))
        {
            return;
        }
        m_buffers.remove(socket);
        ++m_requests;
        const QByteArray header =
            "HTTP/1.1 200 OK\r\n"
            "Content-Type: application/octet-stream\r\n"
            "Content-Length: "_ba +
            QByteArray::number(m_payload.size()) +
            "\r\nConnection: close\r\n\r\n"_ba;
        socket->write(header);
        socket->write(m_payload);
        socket->disconnectFromHost();
    }

    void onDisconnected()
    {
        auto* socket = qobject_cast<QTcpSocket*>(sender());
        if (socket == nullptr)
        {
            return;
        }
        m_buffers.remove(socket);
        socket->deleteLater();
    }

private:
    QTcpServer m_server;
    QByteArray m_payload;
    QHash<QTcpSocket*, QByteArray> m_buffers;
    int m_requests = 0;
};

QString hexDigest(QCryptographicHash::Algorithm algo, const QByteArray& data)
{
    return QString::fromLatin1(QCryptographicHash::hash(data, algo).toHex());
}

ModPlatform::IndexedPack makeTestPack()
{
    ModPlatform::IndexedPack pack;
    pack.addonId = u"test-mod"_s;
    pack.provider = ModPlatform::Provider::MODRINTH;
    pack.name = u"Test Mod"_s;
    pack.slug = u"test-mod"_s;
    return pack;
}

ModPlatform::IndexedVersion makeTestVersion(const QUrl& url,
                                            const QString& filename,
                                            const QString& hash_type,
                                            const QString& hash)
{
    ModPlatform::IndexedVersion version;
    version.addonId = u"test-mod"_s;
    version.fileId = u"ver-1"_s;
    version.version = u"1.0.0"_s;
    version.fileName = filename;
    version.downloadUrl = url.toString();
    version.hash_type = hash_type;
    version.hash = hash;
    return version;
}

bool hasPartFiles(const QDir& dir)
{
    const QStringList entries = dir.entryList(QDir::Files | QDir::Hidden);
    for (const QString& entry : entries)
    {
        if (entry.endsWith(u".part"_s))
        {
            return true;
        }
    }
    return false;
}

}  // namespace

class ModDownloadHashTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testWrongHashFailsWithoutInstallingOrOverwriting()
    {
        const QByteArray served_payload = "corrupted-mod-jar-bytes"_ba;
        const QByteArray existing_payload = "original-trusted-jar-bytes"_ba;
        const QString wrong_sha512 =
            hexDigest(QCryptographicHash::Sha512, "expected-different-bytes"_ba);

        LocalHttpServer server(served_payload);
        QVERIFY(server.start());

        QNetworkAccessManager nam;

        // New mod download with wrong hash must fail, not install, leave no .part
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            ResourceFolderModel mods(temp_dir.path(),
                                     ResourceFolderModel::Kind::Mod, false);

            const QString filename = u"bad-mod.jar"_s;
            ModDownloadTask task(
                makeTestPack(),
                makeTestVersion(server.url(u"/bad-mod.jar"_s), filename,
                                u"sha512"_s, wrong_sha512),
                &mods, false, &nam);

            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(!finished.isEmpty() || finished.wait(5000));
            QVERIFY(!task.wasSuccessful());
            QVERIFY2(task.failReason().contains(u"Checksum mismatch"_s,
                                                Qt::CaseInsensitive),
                     qPrintable(task.failReason()));
            QVERIFY(!QFile::exists(mods.dir().absoluteFilePath(filename)));
            QVERIFY(!hasPartFiles(mods.dir()));
        }

        // Existing mod file must NOT be overwritten on hash mismatch
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            ResourceFolderModel mods(temp_dir.path(),
                                     ResourceFolderModel::Kind::Mod, false);

            const QString filename = u"existing-mod.jar"_s;
            const QString target_path = mods.dir().absoluteFilePath(filename);
            QFile existing(target_path);
            QVERIFY(existing.open(QIODevice::WriteOnly));
            QCOMPARE(existing.write(existing_payload), existing_payload.size());
            existing.close();

            ModDownloadTask task(
                makeTestPack(),
                makeTestVersion(server.url(u"/existing-mod.jar"_s), filename,
                                u"sha512"_s, wrong_sha512),
                &mods, false, &nam);

            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(!finished.isEmpty() || finished.wait(5000));
            QVERIFY(!task.wasSuccessful());
            QVERIFY2(task.failReason().contains(u"Checksum mismatch"_s,
                                                Qt::CaseInsensitive),
                     qPrintable(task.failReason()));

            QFile after(target_path);
            QVERIFY(after.open(QIODevice::ReadOnly));
            QCOMPARE(after.readAll(), existing_payload);
            QVERIFY(!hasPartFiles(mods.dir()));
        }
    }

    void testValidHashesSucceed()
    {
        const QByteArray payload = "valid-mod-archive-payload-1234567890"_ba;
        LocalHttpServer server(payload);
        QVERIFY(server.start());

        QNetworkAccessManager nam;

        struct HashCase
        {
            QString name;
            QCryptographicHash::Algorithm algo;
            bool uppercase_hex;
        };
        const QList<HashCase> cases = {
            {u"sha512"_s, QCryptographicHash::Sha512, false},
            {u"SHA256"_s, QCryptographicHash::Sha256, true},
            {u"sha1"_s, QCryptographicHash::Sha1, false},
            {u"Md5"_s, QCryptographicHash::Md5, true},
        };

        for (const HashCase& tc : cases)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            ResourceFolderModel mods(temp_dir.path(),
                                     ResourceFolderModel::Kind::Mod, false);

            QString digest = hexDigest(tc.algo, payload);
            if (tc.uppercase_hex)
            {
                digest = digest.toUpper();
            }

            const QString filename = tc.name.toLower() + u"-mod.jar"_s;
            ModDownloadTask task(
                makeTestPack(),
                makeTestVersion(server.url(u"/"_s + filename), filename,
                                tc.name, digest),
                &mods, false, &nam);

            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(!finished.isEmpty() || finished.wait(5000));
            QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));

            QFile installed(mods.dir().absoluteFilePath(filename));
            QVERIFY(installed.open(QIODevice::ReadOnly));
            QCOMPARE(installed.readAll(), payload);
            QVERIFY(!hasPartFiles(mods.dir()));
        }
    }

    void testMalformedAndUnsupportedHashFailsCleanly()
    {
        const QByteArray payload = "some-mod-bytes"_ba;
        LocalHttpServer server(payload);
        QVERIFY(server.start());

        QNetworkAccessManager nam;

        const QString valid_sha1 = hexDigest(QCryptographicHash::Sha1, payload);
        const QString non_hex_sha1 = QString(40, u'z');
        const QString padded_non_hex = u"zz"_s + valid_sha1;
        const QString truncated_sha1 = valid_sha1.left(38);

        struct BadCase
        {
            QString hash_type;
            QString hash;
        };
        const QList<BadCase> bad_cases = {
            {u"sha1"_s, non_hex_sha1},
            {u"sha1"_s, padded_non_hex},
            {u"sha1"_s, truncated_sha1},
            {u"sha512"_s, valid_sha1},
            {u"murmur2"_s, u"12345678"_s},
            {QString(), valid_sha1},
        };

        for (const BadCase& tc : bad_cases)
        {
            QTemporaryDir temp_dir;
            QVERIFY(temp_dir.isValid());
            ResourceFolderModel mods(temp_dir.path(),
                                     ResourceFolderModel::Kind::Mod, false);

            const int requests_before = server.requestCount();
            const QString filename = u"malformed-hash.jar"_s;
            ModDownloadTask task(
                makeTestPack(),
                makeTestVersion(server.url(u"/malformed.jar"_s), filename,
                                tc.hash_type, tc.hash),
                &mods, false, &nam);

            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(!finished.isEmpty() || finished.wait(5000));
            QVERIFY(!task.wasSuccessful());
            QVERIFY(!task.failReason().isEmpty());
            QCOMPARE(server.requestCount(), requests_before);
            QVERIFY(!QFile::exists(mods.dir().absoluteFilePath(filename)));
            QVERIFY(!hasPartFiles(mods.dir()));
        }
    }

    void testEmptyHashDownloadsNormally()
    {
        const QByteArray payload = "unhashed-mod-payload"_ba;
        LocalHttpServer server(payload);
        QVERIFY(server.start());

        QNetworkAccessManager nam;
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        ResourceFolderModel mods(temp_dir.path(),
                                 ResourceFolderModel::Kind::Mod, false);

        const QString filename = u"unhashed.jar"_s;
        ModDownloadTask task(
            makeTestPack(),
            makeTestVersion(server.url(u"/unhashed.jar"_s), filename, QString(),
                            QString()),
            &mods, false, &nam);

        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(!finished.isEmpty() || finished.wait(5000));
        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));

        QFile installed(mods.dir().absoluteFilePath(filename));
        QVERIFY(installed.open(QIODevice::ReadOnly));
        QCOMPARE(installed.readAll(), payload);
        QVERIFY(!hasPartFiles(mods.dir()));
    }

    void testChecksumValidatorUnitChecks()
    {
        const QByteArray data = "hello polymc checksum"_ba;
        const QByteArray expected_md5 =
            QCryptographicHash::hash(data, QCryptographicHash::Md5);
        const QByteArray expected_sha1 =
            QCryptographicHash::hash(data, QCryptographicHash::Sha1);
        const QByteArray wrong_sha1 =
            QCryptographicHash::hash("other"_ba, QCryptographicHash::Sha1);

        // 1-arg hash-only constructor computes hash without failing validation
        {
            Net::ChecksumValidator v(QCryptographicHash::Md5);
            v.init();
            v.write(data);
            QVERIFY(bool(v.validate()));
            QCOMPARE(v.hash(), expected_md5);
        }

        // 2-arg verifying constructor succeeds on exact digest
        {
            Net::ChecksumValidator v(QCryptographicHash::Sha1, expected_sha1);
            v.init();
            v.write(data);
            QVERIFY(bool(v.validate()));
        }

        // 2-arg verifying constructor fails on digest mismatch
        {
            Net::ChecksumValidator v(QCryptographicHash::Sha1, wrong_sha1);
            v.init();
            v.write(data);
            const auto res = v.validate();
            QVERIFY(!bool(res));
            QVERIFY(res.error().contains(u"Checksum mismatch"_s,
                                         Qt::CaseInsensitive));
        }

        // 2-arg verifying constructor rejects empty / wrong-length expected bytes
        {
            Net::ChecksumValidator empty_v(QCryptographicHash::Sha1,
                                           QByteArray());
            empty_v.init();
            QVERIFY(!bool(empty_v.validate()));

            Net::ChecksumValidator short_v(QCryptographicHash::Sha1,
                                           QByteArray("short", 5));
            short_v.init();
            QVERIFY(!bool(short_v.validate()));
        }

        // Algorithm name parsing (case-insensitive)
        const auto a512 = Net::ChecksumValidator::parseAlgorithm(u"SHA512");
        QVERIFY(bool(a512) && a512.value() == QCryptographicHash::Sha512);
        const auto a256 = Net::ChecksumValidator::parseAlgorithm(u"Sha256");
        QVERIFY(bool(a256) && a256.value() == QCryptographicHash::Sha256);
        const auto a1 = Net::ChecksumValidator::parseAlgorithm(u"sha1");
        QVERIFY(bool(a1) && a1.value() == QCryptographicHash::Sha1);
        const auto amd5 = Net::ChecksumValidator::parseAlgorithm(u"MD5");
        QVERIFY(bool(amd5) && amd5.value() == QCryptographicHash::Md5);
        QVERIFY(!bool(Net::ChecksumValidator::parseAlgorithm(u"")));
        QVERIFY(!bool(Net::ChecksumValidator::parseAlgorithm(u"murmur2")));

        // Strict hex parsing
        const QString valid_sha1_hex = QString::fromLatin1(expected_sha1.toHex());
        const auto parsed = Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, valid_sha1_hex.toUpper());
        QVERIFY(bool(parsed));
        QCOMPARE(parsed.value(), expected_sha1);

        const QString too_long_sha1 = valid_sha1_hex + u"00"_s;
        const QString non_hex_letter = u"g"_s + valid_sha1_hex.mid(1);
        const QString leading_space = u" "_s + valid_sha1_hex.mid(1);
        const QString fullwidth_zero = u"\uFF10"_s + valid_sha1_hex.mid(1);
        QCOMPARE(fullwidth_zero.size(), 40);

        QVERIFY(!bool(Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, u"")));
        QVERIFY(!bool(Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, valid_sha1_hex.left(39))));
        QVERIFY(!bool(Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, too_long_sha1)));
        QVERIFY(!bool(Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, non_hex_letter)));
        QVERIFY(!bool(Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, leading_space)));
        const auto fullwidth_result = Net::ChecksumValidator::parseHex(
            QCryptographicHash::Sha1, fullwidth_zero);
        QVERIFY(!bool(fullwidth_result));
        QVERIFY(fullwidth_result.error().contains(
            u"non-hexadecimal"_s, Qt::CaseInsensitive));
    }

    void testFlamePackManifestHashParsing()
    {
        const QString sha1_hex =
            hexDigest(QCryptographicHash::Sha1, "flame-file"_ba);
        const QString md5_hex =
            hexDigest(QCryptographicHash::Md5, "flame-file"_ba);

        // SHA-1 preferred when listed before MD5
        {
            Flame::File file;
            const QJsonObject obj =
                QJsonDocument::fromJson(
                    u"{\"id\":1,\"modId\":10,\"fileName\":\"a.jar\","
                    u"\"fileLength\":100,"
                    u"\"downloadUrl\":\"https://edge.forgecdn.net/a.jar\","
                    u"\"hashes\":["
                    u"{\"algo\":1,\"value\":\"%1\"},"
                    u"{\"algo\":2,\"value\":\"%2\"}]}"_s
                        .arg(sha1_hex, md5_hex)
                        .toUtf8())
                    .object();
            QVERIFY(bool(file.parseFromObject(obj)));
            QCOMPARE(file.hash, sha1_hex);
            QCOMPARE(file.hashAlgorithm, QCryptographicHash::Sha1);
        }

        // SHA-1 still preferred when MD5 comes first
        {
            Flame::File file;
            const QJsonObject obj =
                QJsonDocument::fromJson(
                    u"{\"id\":2,\"modId\":10,\"fileName\":\"b.jar\","
                    u"\"fileLength\":100,"
                    u"\"downloadUrl\":\"https://edge.forgecdn.net/b.jar\","
                    u"\"hashes\":["
                    u"{\"algo\":2,\"value\":\"%1\"},"
                    u"{\"algo\":1,\"value\":\"%2\"}]}"_s
                        .arg(md5_hex, sha1_hex)
                        .toUtf8())
                    .object();
            QVERIFY(bool(file.parseFromObject(obj)));
            QCOMPARE(file.hash, sha1_hex);
            QCOMPARE(file.hashAlgorithm, QCryptographicHash::Sha1);
        }

        // Falls back to MD5 when only MD5 is present
        {
            Flame::File file;
            const QJsonObject obj =
                QJsonDocument::fromJson(
                    u"{\"id\":3,\"modId\":10,\"fileName\":\"c.jar\","
                    u"\"fileLength\":100,"
                    u"\"downloadUrl\":\"https://edge.forgecdn.net/c.jar\","
                    u"\"hashes\":[{\"algo\":2,\"value\":\"%1\"}]}"_s
                        .arg(md5_hex)
                        .toUtf8())
                    .object();
            QVERIFY(bool(file.parseFromObject(obj)));
            QCOMPARE(file.hash, md5_hex);
            QCOMPARE(file.hashAlgorithm, QCryptographicHash::Md5);
        }

        // blocked_hashes only collects SHA-1 hashes, never MD5-only files
        {
            Flame::Manifest manifest;
            Flame::File sha1_blocked;
            sha1_blocked.fileId = 101;
            sha1_blocked.projectId = 1;
            manifest.files.insert(101, sha1_blocked);

            Flame::File md5_blocked;
            md5_blocked.fileId = 102;
            md5_blocked.projectId = 2;
            manifest.files.insert(102, md5_blocked);

            const QByteArray response =
                u"{\"data\":["
                u"{\"id\":101,\"modId\":1,\"fileName\":\"blocked_sha1.jar\","
                u"\"downloadUrl\":null,"
                u"\"hashes\":[{\"algo\":1,\"value\":\"%1\"}]},"
                u"{\"id\":102,\"modId\":2,\"fileName\":\"blocked_md5.jar\","
                u"\"downloadUrl\":null,"
                u"\"hashes\":[{\"algo\":2,\"value\":\"%2\"}]}"
                u"]}"_s
                    .arg(sha1_hex.toUpper(), md5_hex)
                    .toUtf8();

            QStringList blocked_hashes;
            QVERIFY(bool(Flame::applyFilesMetadata(manifest, response, true,
                                                   &blocked_hashes)));
            QCOMPARE(blocked_hashes, QStringList{sha1_hex});
            QCOMPARE(manifest.files.value(101).hashAlgorithm,
                     QCryptographicHash::Sha1);
            QCOMPARE(manifest.files.value(102).hashAlgorithm,
                     QCryptographicHash::Md5);
            QCOMPARE(manifest.files.value(102).hash, md5_hex);
        }
    }

    void testSequentialTaskPropagatesChildFailReason()
    {
        {
            SequentialTask seq;
            seq.addTask(
                makeUniqueQObjectPtr<FailingTask>(u"Specific checksum error"_s));
            QSignalSpy finished(&seq, &Task::finished);
            seq.start();
            QVERIFY(!finished.isEmpty() || finished.wait(1000));
            QVERIFY(!seq.wasSuccessful());
            QCOMPARE(seq.failReason(), u"Specific checksum error"_s);
        }

        {
            SequentialTask seq;
            seq.addTask(makeUniqueQObjectPtr<FailingTask>(QString()));
            QSignalSpy finished(&seq, &Task::finished);
            seq.start();
            QVERIFY(!finished.isEmpty() || finished.wait(1000));
            QVERIFY(!seq.wasSuccessful());
            QVERIFY(!seq.failReason().isEmpty());
        }
    }
};

QTEST_GUILESS_MAIN(ModDownloadHashTest)

#include "ModDownloadHash_test.moc"
