// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2026 PolyMC Contributors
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

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QNetworkAccessManager>
#include <QPointer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <filesystem>
#include <system_error>
#include <utility>

#include "FileSystem.h"
#include "ModDownloadTask.h"
#include "minecraft/mod/MetadataHandler.h"
#include "minecraft/mod/Resource.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "minecraft/mod/tasks/BasicFolderLoadTask.h"
#include "modplatform/ModIndex.h"

using namespace Qt::StringLiterals;

namespace
{

class TestHttpServer : public QObject
{
    Q_OBJECT
public:
    enum class Mode
    {
        StatusOk,
        Status404,
        Status500,
        TruncateMidTransfer,
        HoldOpenAfterPartial,
    };

    explicit TestHttpServer(QObject* parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this,
                &TestHttpServer::onNewConnection);
    }

    ~TestHttpServer() override
    {
        closeHeldSocket();
        m_server.close();
    }

    bool start()
    {
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QUrl urlForPath(const QString& path) const
    {
        return QUrl(u"http://127.0.0.1:%1/%2"_s.arg(
            QString::number(m_server.serverPort()), path));
    }

    void setMode(Mode mode, QByteArray body = {})
    {
        m_mode = mode;
        m_body = std::move(body);
        m_request_count = 0;
        closeHeldSocket();
    }

    int requestCount() const noexcept
    {
        return m_request_count;
    }

    void finishHeldTransfer()
    {
        if (!m_held_socket)
        {
            return;
        }
        if (!m_held_remaining.isEmpty())
        {
            m_held_socket->write(m_held_remaining);
            m_held_remaining.clear();
        }
        m_held_socket->flush();
        m_held_socket->disconnectFromHost();
        m_held_socket = nullptr;
    }

    void closeHeldSocket()
    {
        if (m_held_socket)
        {
            m_held_socket->abort();
            m_held_socket = nullptr;
        }
        m_held_remaining.clear();
    }

Q_SIGNALS:
    void partialSent();

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* socket = m_server.nextPendingConnection())
        {
            connect(socket, &QTcpSocket::readyRead, this,
                    &TestHttpServer::onReadyRead);
            connect(socket, &QTcpSocket::disconnected, socket,
                    &QObject::deleteLater);
        }
    }

    void onReadyRead()
    {
        auto* socket = qobject_cast<QTcpSocket*>(sender());
        if (socket == nullptr)
        {
            return;
        }

        // Wait until the full HTTP request headers have arrived.
        QByteArray buffer = socket->property("req_buf").toByteArray();
        buffer.append(socket->readAll());
        socket->setProperty("req_buf", buffer);
        if (!buffer.contains("\r\n\r\n"_ba))
        {
            return;
        }
        if (socket->property("handled").toBool())
        {
            return;
        }
        socket->setProperty("handled", true);
        ++m_request_count;

        switch (m_mode)
        {
            case Mode::StatusOk:
            {
                const QByteArray header =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Connection: close\r\n"
                    "Content-Length: "_ba +
                    QByteArray::number(m_body.size()) + "\r\n\r\n"_ba;
                socket->write(header);
                socket->write(m_body);
                socket->flush();
                socket->disconnectFromHost();
                break;
            }
            case Mode::Status404:
            {
                const QByteArray body = "Not Found"_ba;
                const QByteArray header =
                    "HTTP/1.1 404 Not Found\r\n"
                    "Connection: close\r\n"
                    "Content-Length: "_ba +
                    QByteArray::number(body.size()) + "\r\n\r\n"_ba;
                socket->write(header);
                socket->write(body);
                socket->flush();
                socket->disconnectFromHost();
                break;
            }
            case Mode::Status500:
            {
                const QByteArray body = "Internal Server Error"_ba;
                const QByteArray header =
                    "HTTP/1.1 500 Internal Server Error\r\n"
                    "Connection: close\r\n"
                    "Content-Length: "_ba +
                    QByteArray::number(body.size()) + "\r\n\r\n"_ba;
                socket->write(header);
                socket->write(body);
                socket->flush();
                socket->disconnectFromHost();
                break;
            }
            case Mode::TruncateMidTransfer:
            {
                const QByteArray partial(64, 'X');
                const QByteArray header =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Connection: close\r\n"
                    "Content-Length: 4096\r\n\r\n"_ba;
                socket->write(header);
                socket->write(partial);
                socket->flush();
                socket->waitForBytesWritten(1000);
                socket->abort();
                break;
            }
            case Mode::HoldOpenAfterPartial:
            {
                const QByteArray full =
                    m_body.isEmpty() ? QByteArray(65536, 'Y') : m_body;
                const qsizetype first_chunk_size =
                    full.size() > 64 ? 64 : (full.size() > 1 ? 1 : 0);
                const QByteArray first_chunk = full.left(first_chunk_size);
                m_held_remaining = full.mid(first_chunk_size);
                const QByteArray header =
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: application/octet-stream\r\n"
                    "Connection: close\r\n"
                    "Content-Length: "_ba +
                    QByteArray::number(full.size()) + "\r\n\r\n"_ba;
                socket->write(header);
                if (!first_chunk.isEmpty())
                {
                    socket->write(first_chunk);
                }
                socket->flush();
                m_held_socket = socket;
                Q_EMIT partialSent();
                break;
            }
        }
    }

private:
    QTcpServer m_server;
    Mode m_mode = Mode::StatusOk;
    QByteArray m_body;
    int m_request_count = 0;
    QPointer<QTcpSocket> m_held_socket;
    QByteArray m_held_remaining;
};

struct PermissionGuard
{
    QString path;
    QFile::Permissions original;
    bool active = false;

    ~PermissionGuard()
    {
        if (active)
        {
            QFile::setPermissions(path, original);
        }
    }
};

ModPlatform::IndexedPack makePack(const QString& slug, const QString& name,
                                  const QString& project_id)
{
    ModPlatform::IndexedPack pack;
    pack.slug = slug;
    pack.name = name;
    pack.addonId = project_id;
    pack.provider = ModPlatform::Provider::MODRINTH;
    return pack;
}

QString sha1Hex(QByteArrayView data)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex());
}

ModPlatform::IndexedVersion makeVersion(const QString& filename,
                                        const QString& version_id,
                                        const QString& hash,
                                        const QUrl& download_url)
{
    ModPlatform::IndexedVersion version;
    version.fileName = filename;
    version.fileId = version_id;
    version.version = version_id;
    version.version_number = version_id;
    version.hash_type = u"sha1"_s;
    version.hash = hash;
    version.downloadUrl = download_url.toString();
    return version;
}

bool waitForFinished(QSignalSpy& spy, int timeout_ms = 10000)
{
    return !spy.isEmpty() || spy.wait(timeout_ms);
}

bool writeBytes(const QString& path, const QByteArray& data)
{
    return static_cast<bool>(FS::write(path, data));
}

QByteArray readBytes(const QString& path)
{
    const auto res = FS::read(path);
    return res ? res.value() : QByteArray();
}

bool seedInstalledResource(const QDir& dir, const QDir& index_dir,
                           const QString& disk_filename,
                           const QByteArray& payload,
                           const ModPlatform::IndexedPack& pack,
                           const ModPlatform::IndexedVersion& version)
{
    if (!FS::ensureFolderPathExists(dir.absolutePath()) ||
        !FS::ensureFolderPathExists(index_dir.absolutePath()))
    {
        return false;
    }
    if (!writeBytes(dir.absoluteFilePath(disk_filename), payload))
    {
        return false;
    }
    const auto meta_res = Metadata::create(index_dir, pack, version);
    if (!meta_res)
    {
        return false;
    }
    return static_cast<bool>(Metadata::update(index_dir, meta_res.value()));
}

QStringList findTempArtifacts(const QDir& dir)
{
    QStringList leftovers;
    const auto entries = dir.entryList(
        QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot);
    for (const auto& entry : entries)
    {
        if (entry.endsWith(".part"_L1) || entry.endsWith(".tmp"_L1) ||
            entry.startsWith(".polymc-"_L1))
        {
            leftovers.append(entry);
        }
    }
    return leftovers;
}

bool reloadModel(ResourceFolderModel& model)
{
    QSignalSpy spy(&model, &ResourceFolderModel::updateFinished);
    // update() returns false when an update is already running and schedules a
    // follow-up; updateFinished() is emitted once the final pass completes.
    model.update();
    return waitForFinished(spy, 5000);
}

}  // namespace

class ModDownloadTaskTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testFailedUpdateHttp404SameFilename()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::Status404);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        const QString v1_hash = sha1Hex(v1_bytes);
        const auto v1 = makeVersion(u"coolmod.jar"_s, u"v1"_s, v1_hash,
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod.jar"_s, v1_bytes, pack, v1));
        QVERIFY(reloadModel(model));

        const auto v2 =
            makeVersion(u"coolmod.jar"_s, u"v2"_s, sha1Hex("V2_404"_ba),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QCOMPARE(server.requestCount(), 1);
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod.jar"_s)),
                 v1_bytes);
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
        QCOMPARE(meta.value().hash, v1_hash);
        QCOMPARE(meta.value().filename, u"coolmod.jar"_s);
    }

    void testFailedUpdateHttp500DifferentFilename()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::Status500);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        const QString v1_hash = sha1Hex(v1_bytes);
        const auto v1 = makeVersion(u"coolmod-1.0.jar"_s, u"v1"_s, v1_hash,
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod-1.0.jar"_s, v1_bytes, pack,
                                      v1));
        QVERIFY(reloadModel(model));

        const auto v2 =
            makeVersion(u"coolmod-2.0.jar"_s, u"v2"_s, sha1Hex("V2_500"_ba),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QVERIFY(server.requestCount() >= 1);
        QVERIFY(QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-1.0.jar"_s)));
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod-1.0.jar"_s)),
                 v1_bytes);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
        QCOMPARE(meta.value().hash, v1_hash);
        QCOMPARE(meta.value().filename, u"coolmod-1.0.jar"_s);

        QVERIFY(reloadModel(model));
        QCOMPARE(model.size(), 1);
        const Resource* const res = model.at(0);
        QVERIFY(res != nullptr);
        QCOMPARE(res->status(), ModStatus::Installed);
        QVERIFY(res->metadata() != nullptr);
        QCOMPARE(res->metadata()->version().toString(), u"v1"_s);
    }

    void testFailedUpdateMidTransferDisconnect()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::TruncateMidTransfer);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        const auto v1 = makeVersion(u"coolmod-1.0.jar"_s, u"v1"_s,
                                    sha1Hex(v1_bytes),
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod-1.0.jar"_s, v1_bytes, pack,
                                      v1));
        QVERIFY(reloadModel(model));

        const auto v2 =
            makeVersion(u"coolmod-2.0.jar"_s, u"v2"_s, sha1Hex("V2_TRUNC"_ba),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QVERIFY(server.requestCount() >= 1);
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod-1.0.jar"_s)),
                 v1_bytes);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
        QCOMPARE(meta.value().filename, u"coolmod-1.0.jar"_s);
    }

    void testFailedFreshDownloadWritesNoMetadata()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::Status404);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"freshmod"_s, u"FreshMod"_s, u"proj-2"_s);
        const auto v1 =
            makeVersion(u"freshmod-1.0.jar"_s, u"v1"_s, sha1Hex("FRESH_404"_ba),
                        server.urlForPath(u"fresh.jar"_s));

        QNetworkAccessManager network;
        ModDownloadTask task(pack, v1, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QCOMPARE(server.requestCount(), 1);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"freshmod-1.0.jar"_s)));
        QVERIFY(!QFileInfo::exists(
            model.indexDir().absoluteFilePath(u"freshmod.pw.toml"_s)));
        QVERIFY(!model.indexDir().exists());
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());
    }

    void testAbortedUpdatePreservesOldFileAndMetadata()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::HoldOpenAfterPartial);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        const auto v1 = makeVersion(u"coolmod-1.0.jar"_s, u"v1"_s,
                                    sha1Hex(v1_bytes),
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod-1.0.jar"_s, v1_bytes, pack,
                                      v1));
        QVERIFY(reloadModel(model));

        const auto v2 = makeVersion(u"coolmod-2.0.jar"_s, u"v2"_s,
                                    sha1Hex(QByteArray(65536, 'Y')),
                                    server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy partial_spy(&server, &TestHttpServer::partialSent);
        QSignalSpy finished(&task, &Task::finished);

        task.start();
        QVERIFY(waitForFinished(partial_spy));
        QVERIFY(task.abort());
        QVERIFY(waitForFinished(finished));

        QCOMPARE(task.getState(), Task::State::AbortedByUser);
        QVERIFY(!task.wasSuccessful());
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod-1.0.jar"_s)),
                 v1_bytes);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
        QCOMPARE(meta.value().filename, u"coolmod-1.0.jar"_s);
    }

    void testAbortedFreshDownloadLeavesNothing()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::HoldOpenAfterPartial);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"freshmod"_s, u"FreshMod"_s, u"proj-2"_s);
        const auto v1 = makeVersion(u"freshmod-1.0.jar"_s, u"v1"_s,
                                    sha1Hex(QByteArray(65536, 'Y')),
                                    server.urlForPath(u"fresh.jar"_s));

        QNetworkAccessManager network;
        ModDownloadTask task(pack, v1, &model, true, &network);
        QSignalSpy partial_spy(&server, &TestHttpServer::partialSent);
        QSignalSpy finished(&task, &Task::finished);

        task.start();
        QVERIFY(waitForFinished(partial_spy));
        QVERIFY(task.abort());
        QVERIFY(waitForFinished(finished));

        QCOMPARE(task.getState(), Task::State::AbortedByUser);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"freshmod-1.0.jar"_s)));
        QVERIFY(!QFileInfo::exists(
            model.indexDir().absoluteFilePath(u"freshmod.pw.toml"_s)));
        QVERIFY(!model.indexDir().exists());
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());
    }

    void testSuccessfulUpdateSameFilename()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "NEW_V2_JAR_DATA"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const auto v1 = makeVersion(u"coolmod.jar"_s, u"v1"_s, u"hash_v1"_s,
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod.jar"_s, "OLD_V1"_ba, pack, v1));
        QVERIFY(reloadModel(model));

        const auto v2_hash = sha1Hex(v2_bytes);
        const auto v2 = makeVersion(u"coolmod.jar"_s, u"v2"_s, v2_hash,
                                    server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod.jar"_s)),
                 v2_bytes);
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v2"_s);
        QCOMPARE(meta.value().hash, v2_hash);
        QCOMPARE(meta.value().filename, u"coolmod.jar"_s);
    }

    void testSuccessfulUpdateDifferentFilenameAndSlugRename()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "NEW_V2_JAR_DATA"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto old_pack =
            makePack(u"old-slug"_s, u"CoolMod"_s, u"proj-1"_s);
        const auto v1 = makeVersion(u"coolmod-1.0.jar"_s, u"v1"_s, u"hash_v1"_s,
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod-1.0.jar"_s, "OLD_V1"_ba,
                                      old_pack, v1));
        QVERIFY(reloadModel(model));

        const auto new_pack =
            makePack(u"new-slug"_s, u"CoolMod Renamed"_s, u"proj-1"_s);
        const auto v2 =
            makeVersion(u"coolmod-2.0.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(new_pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-1.0.jar"_s)));
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)),
                 v2_bytes);
        QVERIFY(!QFileInfo::exists(
            model.indexDir().absoluteFilePath(u"old-slug.pw.toml"_s)));
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"new-slug"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v2"_s);
        QCOMPARE(meta.value().filename, u"coolmod-2.0.jar"_s);

        QVERIFY(reloadModel(model));
        QCOMPARE(model.size(), 1);
        const Resource* const res = model.at(0);
        QVERIFY(res != nullptr);
        QCOMPARE(res->status(), ModStatus::Installed);
        QVERIFY(res->metadata() != nullptr);
        QCOMPARE(res->metadata()->slug, u"new-slug"_s);
        QCOMPARE(res->metadata()->version().toString(), u"v2"_s);
    }

    void testDisabledModUpdateFailedAndSucceeded()
    {
        TestHttpServer server;
        QVERIFY(server.start());

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const auto v1 = makeVersion(u"coolmod-1.0.jar"_s, u"v1"_s, u"hash_v1"_s,
                                    server.urlForPath(u"v1.jar"_s));
        const QByteArray v1_bytes = "DISABLED_V1"_ba;
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod-1.0.jar.disabled"_s, v1_bytes,
                                      pack, v1));
        QVERIFY(reloadModel(model));
        QCOMPARE(model.size(), 1);
        const Resource* const initial = model.at(0);
        QVERIFY(initial != nullptr);
        QVERIFY(!initial->enabled());

        // 1. Failed update keeps disabled v1 jar and v1 metadata intact.
        const QByteArray v2_bytes = "DISABLED_V2"_ba;
        server.setMode(TestHttpServer::Mode::Status404);
        const auto v2 =
            makeVersion(u"coolmod-2.0.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        {
            ModDownloadTask fail_task(pack, v2, &model, true, &network);
            QSignalSpy finished(&fail_task, &Task::finished);
            fail_task.start();
            QVERIFY(waitForFinished(finished));
            QVERIFY(!fail_task.wasSuccessful());
        }
        QCOMPARE(
            readBytes(mods_dir.absoluteFilePath(u"coolmod-1.0.jar.disabled"_s)),
            v1_bytes);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar.disabled"_s)));
        {
            const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
            QVERIFY(meta);
            QCOMPARE(meta.value().version().toString(), u"v1"_s);
            QCOMPARE(meta.value().filename, u"coolmod-1.0.jar"_s);
        }

        // 2. Successful update with different filename preserves disabled state.
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);
        {
            ModDownloadTask ok_task(pack, v2, &model, true, &network);
            QSignalSpy finished(&ok_task, &Task::finished);
            ok_task.start();
            QVERIFY(waitForFinished(finished));
            QVERIFY2(ok_task.wasSuccessful(), qPrintable(ok_task.failReason()));
        }
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-1.0.jar.disabled"_s)));
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QCOMPARE(
            readBytes(mods_dir.absoluteFilePath(u"coolmod-2.0.jar.disabled"_s)),
            v2_bytes);
        {
            const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
            QVERIFY(meta);
            QCOMPARE(meta.value().version().toString(), u"v2"_s);
            QCOMPARE(meta.value().filename, u"coolmod-2.0.jar"_s);
        }
        QVERIFY(reloadModel(model));
        QCOMPARE(model.size(), 1);
        const Resource* const updated = model.at(0);
        QVERIFY(updated != nullptr);
        QVERIFY(!updated->enabled());
        QCOMPARE(updated->status(), ModStatus::Installed);
        QVERIFY(updated->metadata() != nullptr);
        QCOMPARE(updated->metadata()->version().toString(), u"v2"_s);

        // 3. Successful update with SAME filename while disabled replaces the
        //    .disabled file in place without creating an enabled duplicate.
        const QByteArray v3_bytes = "DISABLED_V3"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v3_bytes);
        const auto v3 =
            makeVersion(u"coolmod-2.0.jar"_s, u"v3"_s, sha1Hex(v3_bytes),
                        server.urlForPath(u"v3.jar"_s));
        {
            ModDownloadTask same_task(pack, v3, &model, true, &network);
            QSignalSpy finished(&same_task, &Task::finished);
            same_task.start();
            QVERIFY(waitForFinished(finished));
            QVERIFY2(same_task.wasSuccessful(),
                     qPrintable(same_task.failReason()));
        }
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"coolmod-2.0.jar"_s)));
        QCOMPARE(
            readBytes(mods_dir.absoluteFilePath(u"coolmod-2.0.jar.disabled"_s)),
            v3_bytes);
        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v3"_s);
        QCOMPARE(meta.value().filename, u"coolmod-2.0.jar"_s);
    }

    void testMetadataWriteFailureRollsBackFile()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "NEW_V2_JAR_DATA"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const auto v1 = makeVersion(u"coolmod.jar"_s, u"v1"_s, u"hash_v1"_s,
                                    server.urlForPath(u"v1.jar"_s));
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod.jar"_s, v1_bytes, pack, v1));

        // Make .index read-only so Metadata::update fails after download.
        const QString index_path = model.indexDir().absolutePath();
        PermissionGuard guard{index_path, QFile::permissions(index_path), true};
        QVERIFY(QFile::setPermissions(
            index_path, QFileDevice::ReadOwner | QFileDevice::ExeOwner |
                            QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                            QFileDevice::ReadOther | QFileDevice::ExeOther));

        // If running with privileges that bypass directory permissions (e.g.
        // root), skip the read-only permission subtest cleanly.
        const QString probe_path =
            model.indexDir().absoluteFilePath(u"perm_probe.tmp"_s);
        QFile probe(probe_path);
        if (probe.open(QIODevice::WriteOnly))
        {
            probe.close();
            QFile::remove(probe_path);
            QSKIP("Current user can write to read-only directories");
        }

        const auto v2 = makeVersion(u"coolmod.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                                    server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QCOMPARE(server.requestCount(), 1);
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod.jar"_s)),
                 v1_bytes);
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
        QCOMPARE(meta.value().hash, u"hash_v1"_s);
    }

    void testBlockedIndexDirLeavesNoFileOnFreshDownload()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::StatusOk, "NEW_FRESH_JAR"_ba);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        // Create a regular file at .index so index directory creation fails.
        QVERIFY(writeBytes(model.indexDir().absolutePath(), "blocker"_ba));

        const auto pack = makePack(u"freshmod"_s, u"FreshMod"_s, u"proj-9"_s);
        const auto v1 =
            makeVersion(u"freshmod.jar"_s, u"v1"_s, sha1Hex("NEW_FRESH_JAR"_ba),
                        server.urlForPath(u"fresh.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v1, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QCOMPARE(server.requestCount(), 1);
        QVERIFY(!QFileInfo::exists(
            mods_dir.absoluteFilePath(u"freshmod.jar"_s)));
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());
    }

    void testOtherResourceTypes()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        QNetworkAccessManager network;

        // 1. ResourcePack (indexed)
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir dir(FS::pathCombine(tmp.path(), u"resourcepacks"_s));
            ResourceFolderModel model(
                dir, ResourceFolderModel::Kind::ResourcePack, true);

            const auto pack =
                makePack(u"my-rp"_s, u"My Resource Pack"_s, u"rp-1"_s);
            const auto v1 = makeVersion(u"my-rp-1.0.zip"_s, u"v1"_s, u"h1"_s,
                                        server.urlForPath(u"rp1.zip"_s));
            QVERIFY(seedInstalledResource(dir, model.indexDir(),
                                          u"my-rp-1.0.zip"_s, "RP_V1"_ba, pack,
                                          v1));
            QVERIFY(reloadModel(model));

            server.setMode(TestHttpServer::Mode::Status404);
            const auto v2 = makeVersion(u"my-rp-2.0.zip"_s, u"v2"_s,
                                        sha1Hex("RP_V2"_ba),
                                        server.urlForPath(u"rp2.zip"_s));
            ModDownloadTask fail_task(pack, v2, &model, true, &network);
            QSignalSpy fail_spy(&fail_task, &Task::finished);
            fail_task.start();
            QVERIFY(waitForFinished(fail_spy));
            QVERIFY(!fail_task.wasSuccessful());
            QCOMPARE(readBytes(dir.absoluteFilePath(u"my-rp-1.0.zip"_s)),
                     "RP_V1"_ba);
            const auto meta_after_fail =
                Metadata::get(model.indexDir(), u"my-rp"_s);
            QVERIFY(meta_after_fail);
            QCOMPARE(meta_after_fail.value().version().toString(), u"v1"_s);

            server.setMode(TestHttpServer::Mode::StatusOk, "RP_V2"_ba);
            ModDownloadTask ok_task(pack, v2, &model, true, &network);
            QSignalSpy ok_spy(&ok_task, &Task::finished);
            ok_task.start();
            QVERIFY(waitForFinished(ok_spy));
            QVERIFY2(ok_task.wasSuccessful(), qPrintable(ok_task.failReason()));
            QVERIFY(!QFileInfo::exists(
                dir.absoluteFilePath(u"my-rp-1.0.zip"_s)));
            QCOMPARE(readBytes(dir.absoluteFilePath(u"my-rp-2.0.zip"_s)),
                     "RP_V2"_ba);
            const auto meta_after_ok =
                Metadata::get(model.indexDir(), u"my-rp"_s);
            QVERIFY(meta_after_ok);
            QCOMPARE(meta_after_ok.value().version().toString(), u"v2"_s);
        }

        // 2. ShaderPack (indexed) - failed fresh download leaves no metadata
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir dir(FS::pathCombine(tmp.path(), u"shaderpacks"_s));
            ResourceFolderModel model(
                dir, ResourceFolderModel::Kind::ShaderPack, true);

            server.setMode(TestHttpServer::Mode::Status500);
            const auto pack =
                makePack(u"my-shader"_s, u"My Shader"_s, u"sh-1"_s);
            const auto v1 = makeVersion(u"shader-1.0.zip"_s, u"v1"_s,
                                        sha1Hex("SH_V1"_ba),
                                        server.urlForPath(u"sh1.zip"_s));
            ModDownloadTask task(pack, v1, &model, true, &network);
            QSignalSpy spy(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(spy));
            QVERIFY(!task.wasSuccessful());
            QVERIFY(!QFileInfo::exists(
                dir.absoluteFilePath(u"shader-1.0.zip"_s)));
            QVERIFY(!model.indexDir().exists());
        }

        // 3. DataPack (indexed) - failed update preserves old file + metadata
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir dir(FS::pathCombine(tmp.path(), u"datapacks"_s));
            ResourceFolderModel model(dir, ResourceFolderModel::Kind::DataPack,
                                      true);

            const auto pack =
                makePack(u"my-dp"_s, u"My Data Pack"_s, u"dp-1"_s);
            const auto v1 = makeVersion(u"dp-1.0.zip"_s, u"v1"_s, u"h1"_s,
                                        server.urlForPath(u"dp1.zip"_s));
            QVERIFY(seedInstalledResource(dir, model.indexDir(),
                                          u"dp-1.0.zip"_s, "DP_V1"_ba, pack,
                                          v1));
            QVERIFY(reloadModel(model));

            server.setMode(TestHttpServer::Mode::Status404);
            const auto v2 = makeVersion(u"dp-2.0.zip"_s, u"v2"_s,
                                        sha1Hex("DP_V2"_ba),
                                        server.urlForPath(u"dp2.zip"_s));
            ModDownloadTask task(pack, v2, &model, true, &network);
            QSignalSpy spy(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(spy));
            QVERIFY(!task.wasSuccessful());
            QCOMPARE(readBytes(dir.absoluteFilePath(u"dp-1.0.zip"_s)),
                     "DP_V1"_ba);
            const auto meta = Metadata::get(model.indexDir(), u"my-dp"_s);
            QVERIFY(meta);
            QCOMPARE(meta.value().version().toString(), u"v1"_s);
        }

        // 4. TexturePack (unindexed) - never creates .index; preserves on fail
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir dir(FS::pathCombine(tmp.path(), u"texturepacks"_s));
            ResourceFolderModel model(
                dir, ResourceFolderModel::Kind::TexturePack, false);

            QVERIFY(writeBytes(dir.absoluteFilePath(u"tp.zip"_s), "TP_V1"_ba));

            const auto pack =
                makePack(u"my-tp"_s, u"My Texture Pack"_s, u"tp-1"_s);
            const auto v2 = makeVersion(u"tp.zip"_s, u"v2"_s,
                                        sha1Hex("TP_V2"_ba),
                                        server.urlForPath(u"tp2.zip"_s));

            server.setMode(TestHttpServer::Mode::Status404);
            ModDownloadTask fail_task(pack, v2, &model, true, &network);
            QSignalSpy fail_spy(&fail_task, &Task::finished);
            fail_task.start();
            QVERIFY(waitForFinished(fail_spy));
            QVERIFY(!fail_task.wasSuccessful());
            QCOMPARE(readBytes(dir.absoluteFilePath(u"tp.zip"_s)), "TP_V1"_ba);
            QVERIFY(!model.indexDir().exists());

            server.setMode(TestHttpServer::Mode::StatusOk, "TP_V2"_ba);
            ModDownloadTask ok_task(pack, v2, &model, true, &network);
            QSignalSpy ok_spy(&ok_task, &Task::finished);
            ok_task.start();
            QVERIFY(waitForFinished(ok_spy));
            QVERIFY2(ok_task.wasSuccessful(), qPrintable(ok_task.failReason()));
            QCOMPARE(readBytes(dir.absoluteFilePath(u"tp.zip"_s)), "TP_V2"_ba);
            QVERIFY(!model.indexDir().exists());
        }
    }

    void testRunningInstanceLockedDuringDownload()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::HoldOpenAfterPartial,
                       "NEW_V2_JAR_DATA_LOCKED"_ba);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);
        model.enableAdding(true);

        const auto pack = makePack(u"coolmod"_s, u"CoolMod"_s, u"proj-1"_s);
        const auto v1 = makeVersion(u"coolmod.jar"_s, u"v1"_s, u"hash_v1"_s,
                                    server.urlForPath(u"v1.jar"_s));
        const QByteArray v1_bytes = "OLD_V1_JAR_DATA"_ba;
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"coolmod.jar"_s, v1_bytes, pack, v1));
        QVERIFY(reloadModel(model));

        const auto v2 =
            makeVersion(u"coolmod.jar"_s, u"v2"_s,
                        sha1Hex("NEW_V2_JAR_DATA_LOCKED"_ba),
                        server.urlForPath(u"v2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy partial_spy(&server, &TestHttpServer::partialSent);
        QSignalSpy finished(&task, &Task::finished);

        task.start();
        QVERIFY(waitForFinished(partial_spy));

        // Simulate the instance starting while the download is in flight.
        model.disableInteraction(true);
        server.finishHeldTransfer();
        QVERIFY(waitForFinished(finished));

        QVERIFY(!task.wasSuccessful());
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"coolmod.jar"_s)),
                 v1_bytes);
        QVERIFY(findTempArtifacts(mods_dir).isEmpty());

        const auto meta = Metadata::get(model.indexDir(), u"coolmod"_s);
        QVERIFY(meta);
        QCOMPARE(meta.value().version().toString(), u"v1"_s);
    }

    void testUpdateWithoutPriorModelLoadAndMultiProviderSameId()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "MODRINTH_V2"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        // Deliberately do NOT call reloadModel(model) before running the task.
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        // Seed a CurseForge mod and a Modrinth mod sharing numeric/string ID
        // "12345" under different slugs so findExisting() must match provider.
        ModPlatform::IndexedPack flame_pack;
        flame_pack.slug = u"aaa-flame-mod"_s;
        flame_pack.name = u"Flame Mod"_s;
        flame_pack.addonId = 12345;
        flame_pack.provider = ModPlatform::Provider::FLAME;
        const auto flame_v1 =
            makeVersion(u"flame-1.0.jar"_s, u"999"_s, u"fh1"_s,
                        server.urlForPath(u"f1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"flame-1.0.jar"_s, "FLAME_V1"_ba,
                                      flame_pack, flame_v1));

        ModPlatform::IndexedPack mr_old_pack =
            makePack(u"zzz-old-mr-slug"_s, u"MR Mod"_s, u"12345"_s);
        const auto mr_v1 = makeVersion(u"mr-1.0.jar"_s, u"v1"_s, u"mh1"_s,
                                       server.urlForPath(u"m1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"mr-1.0.jar"_s, "MR_V1"_ba, mr_old_pack,
                                      mr_v1));

        // Update the Modrinth mod with a renamed slug and new filename.
        ModPlatform::IndexedPack mr_new_pack =
            makePack(u"zzz-new-mr-slug"_s, u"MR Mod"_s, u"12345"_s);
        const auto mr_v2 =
            makeVersion(u"mr-2.0.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                        server.urlForPath(u"m2.jar"_s));
        QNetworkAccessManager network;
        ModDownloadTask task(mr_new_pack, mr_v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
        // Old Modrinth jar and slug metadata are cleaned up even without prior
        // model load, while the CurseForge mod with ID 12345 stays untouched.
        QVERIFY(!QFileInfo::exists(mods_dir.absoluteFilePath(u"mr-1.0.jar"_s)));
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"mr-2.0.jar"_s)),
                 v2_bytes);
        QVERIFY(!QFileInfo::exists(
            model.indexDir().absoluteFilePath(u"zzz-old-mr-slug.pw.toml"_s)));
        const auto mr_meta =
            Metadata::get(model.indexDir(), u"zzz-new-mr-slug"_s);
        QVERIFY(mr_meta);
        QCOMPARE(mr_meta.value().version().toString(), u"v2"_s);

        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"flame-1.0.jar"_s)),
                 "FLAME_V1"_ba);
        const auto flame_meta =
            Metadata::get(model.indexDir(), u"aaa-flame-mod"_s);
        QVERIFY(flame_meta);
        QCOMPARE(flame_meta.value().filename, u"flame-1.0.jar"_s);
    }

    void testFolderLoadSkipsTempArtifacts()
    {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        const QDir index_dir(mods_dir.absoluteFilePath(u".index"_s));
        QVERIFY(FS::ensureFolderPathExists(index_dir.absolutePath()));

        QVERIFY(writeBytes(mods_dir.absoluteFilePath(u"real-mod.jar"_s),
                           "REAL_MOD"_ba));
        QVERIFY(writeBytes(
            mods_dir.absoluteFilePath(u".polymc-dl-0123456789abcdef.tmp"_s),
            "STAGED"_ba));
        QVERIFY(writeBytes(mods_dir.absoluteFilePath(
                               u".polymc-dl-0123456789abcdef.tmp.abc.part"_s),
                           "PARTIAL"_ba));
        QVERIFY(writeBytes(
            mods_dir.absoluteFilePath(u".polymc-bak-fedcba9876543210.tmp"_s),
            "BACKUP"_ba));

        // Include QDir::Hidden so POSIX exercises the same leading-dot entries
        // that Windows returns without FILE_ATTRIBUTE_HIDDEN.
        QDir scan_dir(mods_dir.absolutePath());
        scan_dir.setFilter(QDir::Readable | QDir::NoDotAndDotDot | QDir::Files |
                           QDir::Dirs | QDir::Hidden);

        BasicFolderLoadTask load_task(scan_dir, index_dir, true, false,
                                      nullptr);
        load_task.start();

        QVERIFY2(load_task.wasSuccessful(), qPrintable(load_task.failReason()));
        const auto& resources = load_task.result().resources;
        QCOMPARE(resources.size(), size_t{1});
        QVERIFY(resources.contains(u"real-mod.jar"_s));
        QVERIFY(!resources.contains(u".index"_s));
        QVERIFY(!resources.contains(u".polymc-dl-0123456789abcdef.tmp"_s));
        QVERIFY(
            !resources.contains(u".polymc-dl-0123456789abcdef.tmp.abc.part"_s));
        QVERIFY(!resources.contains(u".polymc-bak-fedcba9876543210.tmp"_s));
    }

    void testDirectoryCollisionLeavesDirectoryUntouched()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        server.setMode(TestHttpServer::Mode::StatusOk, "NEW_PACK_ARCHIVE"_ba);
        QNetworkAccessManager network;

        // 1. Existing directory matching target_name
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir packs_dir(
                FS::pathCombine(tmp.path(), u"resourcepacks"_s));
            ResourceFolderModel model(
                packs_dir, ResourceFolderModel::Kind::ResourcePack, true);

            const QString target_dir_path =
                packs_dir.absoluteFilePath(u"unpacked-pack.zip"_s);
            QVERIFY(FS::ensureFolderPathExists(target_dir_path));
            const QString marker_path =
                FS::pathCombine(target_dir_path, u"pack.mcmeta"_s);
            QVERIFY(writeBytes(marker_path, "USER_PACK_DATA"_ba));

            const auto pack =
                makePack(u"unpacked-pack"_s, u"Unpacked Pack"_s, u"rp-dir"_s);
            const auto v1 =
                makeVersion(u"unpacked-pack.zip"_s, u"v1"_s,
                            sha1Hex("NEW_PACK_ARCHIVE"_ba),
                            server.urlForPath(u"rp.zip"_s));
            ModDownloadTask task(pack, v1, &model, true, &network);
            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(finished));

            QVERIFY(!task.wasSuccessful());
            QVERIFY(task.failReason().contains(u"directory"_s,
                                               Qt::CaseInsensitive));
            QVERIFY(QFileInfo(target_dir_path).isDir());
            QCOMPARE(readBytes(marker_path), "USER_PACK_DATA"_ba);
            QVERIFY(findTempArtifacts(packs_dir).isEmpty());
            QVERIFY(!model.indexDir().exists());
        }

        // 2. Existing symlink to a directory matching target_name
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir packs_dir(
                FS::pathCombine(tmp.path(), u"resourcepacks"_s));
            QVERIFY(FS::ensureFolderPathExists(packs_dir.absolutePath()));
            ResourceFolderModel model(
                packs_dir, ResourceFolderModel::Kind::ResourcePack, true);

            const QString external_dir =
                FS::pathCombine(tmp.path(), u"external-pack"_s);
            QVERIFY(FS::ensureFolderPathExists(external_dir));
            const QString marker_path =
                FS::pathCombine(external_dir, u"pack.mcmeta"_s);
            QVERIFY(writeBytes(marker_path, "LINKED_DIR_DATA"_ba));

            const QString link_path =
                packs_dir.absoluteFilePath(u"linked-pack.zip"_s);
#ifdef Q_OS_WIN
            const std::filesystem::path target_fs(external_dir.toStdWString());
            const std::filesystem::path link_fs(link_path.toStdWString());
#else
            const std::filesystem::path target_fs(
                QFile::encodeName(external_dir).toStdString());
            const std::filesystem::path link_fs(
                QFile::encodeName(link_path).toStdString());
#endif
            std::error_code ec;
            std::filesystem::create_directory_symlink(target_fs, link_fs, ec);
#ifndef Q_OS_WIN
            QVERIFY2(!ec, ec.message().c_str());
#else
            if (ec)
            {
                return;
            }
#endif
            QVERIFY(QFileInfo(link_path).isSymLink());
            QVERIFY(QFileInfo(link_path).isDir());

            server.setMode(TestHttpServer::Mode::StatusOk,
                           "NEW_LINK_ARCHIVE"_ba);
            const auto pack =
                makePack(u"linked-pack"_s, u"Linked Pack"_s, u"rp-link"_s);
            const auto v1 =
                makeVersion(u"linked-pack.zip"_s, u"v1"_s,
                            sha1Hex("NEW_LINK_ARCHIVE"_ba),
                            server.urlForPath(u"linked.zip"_s));
            ModDownloadTask task(pack, v1, &model, true, &network);
            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(finished));

            QVERIFY(!task.wasSuccessful());
            QVERIFY(task.failReason().contains(u"directory"_s,
                                               Qt::CaseInsensitive));
            QVERIFY(QFileInfo(link_path).isSymLink());
            QVERIFY(QFileInfo(link_path).isDir());
            QCOMPARE(readBytes(marker_path), "LINKED_DIR_DATA"_ba);
            QVERIFY(findTempArtifacts(packs_dir).isEmpty());
            QVERIFY(!model.indexDir().exists());
        }
    }

    void testSupersededCleanupNeverDeletesDirectoryOrIndex()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "SAFE_MOD_V2"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);
        QNetworkAccessManager network;

        // 1. Metadata claiming old filename is ".index" must never delete .index
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      true);
            QVERIFY(FS::ensureFolderPathExists(model.indexDir().absolutePath()));

            const auto pack =
                makePack(u"bad-index-mod"_s, u"BadIndex"_s, u"proj-idx"_s);
            const auto v1 =
                makeVersion(u".index"_s, u"v1"_s, sha1Hex("dummy"_ba),
                            server.urlForPath(u"v1.jar"_s));
            const auto meta_res = Metadata::create(model.indexDir(), pack, v1);
            QVERIFY(meta_res);
            QVERIFY(Metadata::update(model.indexDir(), meta_res.value()));

            const auto v2 =
                makeVersion(u"bad-index-mod-2.jar"_s, u"v2"_s,
                            sha1Hex(v2_bytes), server.urlForPath(u"v2.jar"_s));
            ModDownloadTask task(pack, v2, &model, true, &network);
            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(finished));

            QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
            QVERIFY(model.indexDir().exists());
            QVERIFY(Metadata::get(model.indexDir(), u"bad-index-mod"_s));
            QCOMPARE(
                readBytes(mods_dir.absoluteFilePath(u"bad-index-mod-2.jar"_s)),
                v2_bytes);
        }

        // 2. Metadata claiming old filename is a user directory must leave it
        //    untouched
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      true);
            const QString user_dir = mods_dir.absoluteFilePath(u"user-dir"_s);
            const QString marker = FS::pathCombine(user_dir, u"keep.txt"_s);
            QVERIFY(writeBytes(marker, "KEEP_ME"_ba));
            QVERIFY(FS::ensureFolderPathExists(model.indexDir().absolutePath()));

            const auto pack =
                makePack(u"bad-dir-mod"_s, u"BadDir"_s, u"proj-dir"_s);
            const auto v1 =
                makeVersion(u"user-dir"_s, u"v1"_s, sha1Hex("dummy"_ba),
                            server.urlForPath(u"v1.jar"_s));
            const auto meta_res = Metadata::create(model.indexDir(), pack, v1);
            QVERIFY(meta_res);
            QVERIFY(Metadata::update(model.indexDir(), meta_res.value()));

            const auto v2 =
                makeVersion(u"bad-dir-mod-2.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                            server.urlForPath(u"v2.jar"_s));
            ModDownloadTask task(pack, v2, &model, true, &network);
            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(finished));

            QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
            QVERIFY(QFileInfo(user_dir).isDir());
            QCOMPARE(readBytes(marker), "KEEP_ME"_ba);
            QCOMPARE(
                readBytes(mods_dir.absoluteFilePath(u"bad-dir-mod-2.jar"_s)),
                v2_bytes);
        }

        // 3. Disabled uppercase file alongside a same-stem user directory must
        //    remove only the superseded file without touching the directory.
        {
            QTemporaryDir tmp;
            QVERIFY(tmp.isValid());
            const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
            ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                      true);
            const QString user_dir = mods_dir.absoluteFilePath(u"foo.jar"_s);
            const QString marker = FS::pathCombine(user_dir, u"keep.txt"_s);
            QVERIFY(writeBytes(marker, "KEEP_FOO_DIR"_ba));
            const QString disabled_path =
                mods_dir.absoluteFilePath(u"foo.jar.DISABLED"_s);
            QVERIFY(writeBytes(disabled_path, "OLD_DISABLED"_ba));
            QVERIFY(FS::ensureFolderPathExists(model.indexDir().absolutePath()));

            const auto pack = makePack(u"foo-mod"_s, u"FooMod"_s, u"proj-foo"_s);
            const auto v1 = makeVersion(u"foo.jar"_s, u"v1"_s,
                                        sha1Hex("OLD_DISABLED"_ba),
                                        server.urlForPath(u"v1.jar"_s));
            const auto meta_res = Metadata::create(model.indexDir(), pack, v1);
            QVERIFY(meta_res);
            QVERIFY(Metadata::update(model.indexDir(), meta_res.value()));
            QVERIFY(reloadModel(model));

            const auto v2 =
                makeVersion(u"foo-2.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                            server.urlForPath(u"v2.jar"_s));
            ModDownloadTask task(pack, v2, &model, true, &network);
            QSignalSpy finished(&task, &Task::finished);
            task.start();
            QVERIFY(waitForFinished(finished));

            QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
            QVERIFY(QFileInfo(user_dir).isDir());
            QCOMPARE(readBytes(marker), "KEEP_FOO_DIR"_ba);
            QVERIFY(!QFileInfo::exists(disabled_path));
            QCOMPARE(
                readBytes(mods_dir.absoluteFilePath(u"foo-2.jar.disabled"_s)),
                v2_bytes);
        }
    }

    void testCaseOnlyRenamePreservesNewFile()
    {
        TestHttpServer server;
        QVERIFY(server.start());
        const QByteArray v2_bytes = "CASE_RENAMED_V2"_ba;
        server.setMode(TestHttpServer::Mode::StatusOk, v2_bytes);
        QNetworkAccessManager network;

        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QDir mods_dir(FS::pathCombine(tmp.path(), u"mods"_s));
        ResourceFolderModel model(mods_dir, ResourceFolderModel::Kind::Mod,
                                  true);

        const auto pack = makePack(u"case-mod"_s, u"CaseMod"_s, u"proj-case"_s);
        const auto v1 = makeVersion(u"CaseMod.jar"_s, u"v1"_s,
                                    sha1Hex("OLD_V1"_ba),
                                    server.urlForPath(u"v1.jar"_s));
        QVERIFY(seedInstalledResource(mods_dir, model.indexDir(),
                                      u"CaseMod.jar"_s, "OLD_V1"_ba, pack, v1));
        QVERIFY(reloadModel(model));

        const auto v2 =
            makeVersion(u"casemod.jar"_s, u"v2"_s, sha1Hex(v2_bytes),
                        server.urlForPath(u"v2.jar"_s));
        ModDownloadTask task(pack, v2, &model, true, &network);
        QSignalSpy finished(&task, &Task::finished);
        task.start();
        QVERIFY(waitForFinished(finished));

        QVERIFY2(task.wasSuccessful(), qPrintable(task.failReason()));
        QCOMPARE(readBytes(mods_dir.absoluteFilePath(u"casemod.jar"_s)),
                 v2_bytes);
    }
};

QTEST_GUILESS_MAIN(ModDownloadTaskTest)

#include "ModDownloadTask_test.moc"
