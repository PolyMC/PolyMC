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

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QSignalSpy>
#include <QTest>
#include <QThread>

#include <LocalPeer.h>

#include "ApplicationMessage.h"
#include "cli/ExitCode.h"

#ifndef Q_OS_WIN
#include <sys/stat.h>
#endif

#include <utility>

using namespace Qt::StringLiterals;

namespace LaunchCliTestDetail
{

class PeerRequestThread : public QThread
{
public:
    PeerRequestThread(const ApplicationId& app_id, QByteArray payload,
                      int timeout_ms)
        : m_app_id(app_id),
          m_payload(std::move(payload)),
          m_timeout_ms(timeout_ms)
    {
    }

    LocalPeerRequestStatus status() const noexcept
    {
        return m_status;
    }

    const QByteArray& reply() const noexcept
    {
        return m_reply;
    }

protected:
    void run() override
    {
        LocalPeer sender(nullptr, m_app_id);
        m_status = sender.sendRequestToExisting(m_payload, m_reply,
                                                m_timeout_ms);
    }

private:
    ApplicationId m_app_id;
    QByteArray m_payload;
    int m_timeout_ms = 0;
    LocalPeerRequestStatus m_status = LocalPeerRequestStatus::Failed;
    QByteArray m_reply;
};

class PeerLegacySendThread : public QThread
{
public:
    PeerLegacySendThread(const ApplicationId& app_id, QByteArray payload,
                         int timeout_ms)
        : m_app_id(app_id),
          m_payload(std::move(payload)),
          m_timeout_ms(timeout_ms)
    {
    }

    bool sent() const noexcept
    {
        return m_sent;
    }

protected:
    void run() override
    {
        LocalPeer sender(nullptr, m_app_id);
        m_sent = sender.sendMessageWithStatus(m_payload, m_timeout_ms) ==
                 LocalPeer::SendStatus::Delivered;
    }

private:
    ApplicationId m_app_id;
    QByteArray m_payload;
    int m_timeout_ms = 0;
    bool m_sent = false;
};

class RawSocketWriteThread : public QThread
{
public:
    RawSocketWriteThread(QString socket_name, QByteArray raw_bytes)
        : m_socket_name(std::move(socket_name)),
          m_raw_bytes(std::move(raw_bytes))
    {
    }

protected:
    void run() override
    {
        QLocalSocket socket;
        socket.connectToServer(m_socket_name);
        if (!socket.waitForConnected(1000))
        {
            return;
        }
        socket.write(m_raw_bytes);
        socket.flush();
        socket.waitForBytesWritten(500);
        socket.disconnectFromServer();
    }

private:
    QString m_socket_name;
    QByteArray m_raw_bytes;
};

class EchoPeerResponder : public QObject
{
    Q_OBJECT

public:
    explicit EchoPeerResponder(QObject* parent = nullptr) : QObject(parent) {}

public Q_SLOTS:
    void onRequest(const QByteArray& raw_message, QByteArray* reply)
    {
        ApplicationMessage msg;
        if (const auto parsed = msg.parse(raw_message); !parsed)
        {
            ApplicationMessageReply err;
            err.ok = false;
            err.exit_code = Cli::toInt(Cli::ExitCode::UsageError);
            err.message = parsed.error();
            *reply = err.serialize();
            return;
        }

        ApplicationMessageReply resp;
        if (msg.command == "kill"_L1 && msg.args.value(u"id"_s) == "missing"_L1)
        {
            resp.ok = false;
            resp.exit_code = Cli::toInt(Cli::ExitCode::NotFound);
            resp.message = u"Instance 'missing' not found."_s;
        }
        else
        {
            resp.ok = true;
            resp.exit_code = Cli::toInt(Cli::ExitCode::Success);
            resp.message = u"Handled "_s + msg.command;
        }
        *reply = resp.serialize();
    }
};

}  // namespace LaunchCliTestDetail

class LaunchCliTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_applicationMessageValid()
    {
        ApplicationMessage msg;
        msg.command = u"launch"_s;
        msg.args.insert(u"id"_s, u"my-inst"_s);
        msg.args.insert(u"mode"_s, u"offline"_s);
        msg.args.insert(u"offlineName"_s, u"Steve"_s);
        msg.args.insert(u"server"_s, u"[::1]:25565"_s);
        msg.args.insert(u"noninteractive"_s, u"true"_s);

        const QByteArray bytes = msg.serialize();
        ApplicationMessage parsed;
        const auto res = parsed.parse(bytes);
        QVERIFY2(res, res ? "" : qPrintable(res.error()));
        QCOMPARE(parsed.command, u"launch"_s);
        QCOMPARE(parsed.args, msg.args);

        // Missing "args" object is allowed for backward compatibility.
        ApplicationMessage minimal;
        const auto min_res = minimal.parse("{\"command\":\"activate\"}");
        QVERIFY2(min_res, min_res ? "" : qPrintable(min_res.error()));
        QCOMPARE(minimal.command, u"activate"_s);
        QVERIFY(minimal.args.isEmpty());
    }

    void test_applicationMessageInvalid_data()
    {
        QTest::addColumn<QByteArray>("payload");

        QTest::newRow("empty") << QByteArray();
        QTest::newRow("invalid json") << QByteArray("{not json");
        QTest::newRow("json array") << QByteArray("[]");
        QTest::newRow("missing command") << QByteArray("{\"args\":{}}");
        QTest::newRow("empty command") << QByteArray("{\"command\":\"\"}");
        QTest::newRow("whitespace command")
            << QByteArray("{\"command\":\"launch now\"}");
        QTest::newRow("control char command")
            << QByteArray("{\"command\":\"kill\\n\"}");
        QTest::newRow("c1 control char command")
            << QByteArray("{\"command\":\"kill\xc2\x9b\"}");
        QTest::newRow("numeric command") << QByteArray("{\"command\":42}");
        QTest::newRow("unknown top-level key")
            << QByteArray("{\"command\":\"activate\",\"extra\":1}");
        QTest::newRow("args not object")
            << QByteArray("{\"command\":\"kill\",\"args\":[]}");
        QTest::newRow("arg value integer")
            << QByteArray("{\"command\":\"kill\",\"args\":{\"id\":123}}");
        QTest::newRow("arg value bool")
            << QByteArray("{\"command\":\"kill\",\"args\":{\"id\":true}}");
        QTest::newRow("arg value null")
            << QByteArray("{\"command\":\"kill\",\"args\":{\"id\":null}}");
    }

    void test_applicationMessageInvalid()
    {
        QFETCH(QByteArray, payload);

        ApplicationMessage parsed;
        const auto res = parsed.parse(payload);
        QVERIFY(!res);
        QVERIFY(!res.error().isEmpty());
    }

    void test_applicationMessageReplyValid()
    {
        ApplicationMessageReply reply;
        reply.ok = false;
        reply.exit_code = Cli::toInt(Cli::ExitCode::NotFound);
        reply.message = u"Instance 'nope' not found."_s;

        const QByteArray bytes = reply.serialize();
        ApplicationMessageReply parsed;
        const auto res = parsed.parse(bytes);
        QVERIFY2(res, res ? "" : qPrintable(res.error()));
        QCOMPARE(parsed.ok, false);
        QCOMPARE(parsed.exit_code, 3);
        QCOMPARE(parsed.message, u"Instance 'nope' not found."_s);

        // Minimal reply without optional message field
        ApplicationMessageReply minimal;
        const auto min_res =
            minimal.parse("{\"ok\":true,\"exitCode\":0}");
        QVERIFY2(min_res, min_res ? "" : qPrintable(min_res.error()));
        QCOMPARE(minimal.ok, true);
        QCOMPARE(minimal.exit_code, 0);
        QVERIFY(minimal.message.isEmpty());
        QCOMPARE(minimal.cliExitCode(), Cli::ExitCode::Success);

        // ok=false with exitCode=0 must map to GeneralFailure, never Success.
        ApplicationMessageReply failed_zero;
        failed_zero.ok = false;
        failed_zero.exit_code = 0;
        QCOMPARE(failed_zero.cliExitCode(), Cli::ExitCode::GeneralFailure);
    }

    void test_applicationMessageReplyInvalid_data()
    {
        QTest::addColumn<QByteArray>("payload");

        QTest::newRow("invalid json") << QByteArray("bad");
        QTest::newRow("missing ok") << QByteArray("{\"exitCode\":0}");
        QTest::newRow("missing exitCode") << QByteArray("{\"ok\":true}");
        QTest::newRow("ok wrong type")
            << QByteArray("{\"ok\":\"yes\",\"exitCode\":0}");
        QTest::newRow("exitCode negative")
            << QByteArray("{\"ok\":false,\"exitCode\":-1}");
        QTest::newRow("exitCode too large")
            << QByteArray("{\"ok\":false,\"exitCode\":256}");
        QTest::newRow("unknown field")
            << QByteArray("{\"ok\":true,\"exitCode\":0,\"extra\":true}");
        QTest::newRow("message non-string")
            << QByteArray("{\"ok\":true,\"exitCode\":0,\"message\":5}");
    }

    void test_applicationMessageReplyInvalid()
    {
        QFETCH(QByteArray, payload);

        ApplicationMessageReply parsed;
        const auto res = parsed.parse(payload);
        QVERIFY(!res);
        QVERIFY(!res.error().isEmpty());
    }

    void test_localPeerRequestReplyAndCompatibility()
    {
        using namespace LaunchCliTestDetail;

        const QString unique_id =
            u"launch-cli-peer-%1"_s.arg(QCoreApplication::applicationPid());
        ApplicationId app_id = ApplicationId::fromCustomId(unique_id);

        // 1. Server with requestReceived handler: request/reply, error reply,
        //    malformed request rejection, legacy ack-only client compatibility,
        //    and oversized/truncated wire framing resilience.
        {
            LocalPeer server_peer(nullptr, app_id);
            QVERIFY(!server_peer.isClient());

            EchoPeerResponder responder;
            connect(&server_peer, &LocalPeer::requestReceived, &responder,
                    &EchoPeerResponder::onRequest);

            // Success round-trip
            {
                ApplicationMessage req;
                req.command = u"pause"_s;
                req.args.insert(u"id"_s, u"inst1"_s);

                PeerRequestThread client(app_id, req.serialize(), 2000);
                client.start();
                QTRY_VERIFY_WITH_TIMEOUT(client.isFinished(), 3000);
                QVERIFY(client.wait());
                QCOMPARE(client.status(), LocalPeerRequestStatus::Ok);

                ApplicationMessageReply reply;
                const auto parsed = reply.parse(client.reply());
                QVERIFY2(parsed, parsed ? "" : qPrintable(parsed.error()));
                QCOMPARE(reply.ok, true);
                QCOMPARE(reply.exit_code, 0);
                QCOMPARE(reply.message, u"Handled pause"_s);
            }

            // Structured error reply ("not found")
            {
                ApplicationMessage req;
                req.command = u"kill"_s;
                req.args.insert(u"id"_s, u"missing"_s);

                PeerRequestThread client(app_id, req.serialize(), 2000);
                client.start();
                QTRY_VERIFY_WITH_TIMEOUT(client.isFinished(), 3000);
                QVERIFY(client.wait());
                QCOMPARE(client.status(), LocalPeerRequestStatus::Ok);

                ApplicationMessageReply reply;
                QVERIFY(reply.parse(client.reply()));
                QCOMPARE(reply.ok, false);
                QCOMPARE(reply.exit_code,
                         Cli::toInt(Cli::ExitCode::NotFound));
            }

            // Malformed JSON payload rejected in reply
            {
                PeerRequestThread client(app_id, QByteArray("not-json"), 2000);
                client.start();
                QTRY_VERIFY_WITH_TIMEOUT(client.isFinished(), 3000);
                QVERIFY(client.wait());
                QCOMPARE(client.status(), LocalPeerRequestStatus::Ok);

                ApplicationMessageReply reply;
                QVERIFY(reply.parse(client.reply()));
                QCOMPARE(reply.ok, false);
                QCOMPARE(reply.exit_code,
                         Cli::toInt(Cli::ExitCode::UsageError));
            }

            // Legacy one-way client (only reads "ack") stays compatible
            {
                ApplicationMessage req;
                req.command = u"activate"_s;

                PeerLegacySendThread legacy(app_id, req.serialize(), 2000);
                legacy.start();
                QTRY_VERIFY_WITH_TIMEOUT(legacy.isFinished(), 3000);
                QVERIFY(legacy.wait());
                QVERIFY(legacy.sent());
            }

            // Oversized length header is dropped without crashing server
            {
                QByteArray oversized;
                QDataStream ds(&oversized, QIODevice::WriteOnly);
                ds << static_cast<quint32>(64 * 1024 * 1024);

                RawSocketWriteThread raw(server_peer.socketPath(), oversized);
                raw.start();
                QTRY_VERIFY_WITH_TIMEOUT(raw.isFinished(), 2000);
                QVERIFY(raw.wait());

                // Server still answers valid requests right after
                ApplicationMessage req;
                req.command = u"resume"_s;
                req.args.insert(u"id"_s, u"inst1"_s);

                PeerRequestThread client(app_id, req.serialize(), 2000);
                client.start();
                QTRY_VERIFY_WITH_TIMEOUT(client.isFinished(), 3000);
                QVERIFY(client.wait());
                QCOMPARE(client.status(), LocalPeerRequestStatus::Ok);
            }
        }

        // 2. Lock-only peer (no QLocalServer): returns NotConnected
        {
            LocalPeer lock_only(nullptr, app_id);
            QVERIFY(lock_only.tryAcquireLock());

            LocalPeer client(nullptr, app_id);
            QByteArray reply;
            const auto status = client.sendRequestToExisting(
                QByteArray("{\"command\":\"kill\",\"args\":{\"id\":\"a\"}}"),
                reply, 200);
            QCOMPARE(status, LocalPeerRequestStatus::NotConnected);
        }
    }

#ifndef Q_OS_WIN
    void test_localPeerSocketPermissionsAndStaleSocket()
    {
        struct UmaskGuard
        {
            mode_t m_prev;
            explicit UmaskGuard(mode_t mask) : m_prev(::umask(mask)) {}
            ~UmaskGuard()
            {
                ::umask(m_prev);
            }
        };

        const QString unique_id =
            u"launch-cli-perm-%1"_s.arg(QCoreApplication::applicationPid());
        ApplicationId app_id = ApplicationId::fromCustomId(unique_id);
        QString sock_path;
        {
            LocalPeer path_probe(nullptr, app_id);
            sock_path = path_probe.socketPath();
        }

        // Simulate an older PolyMC build leaving behind a stale socket file
        // with group-writable permissions (0775) under umask 0002.
        UmaskGuard umask_guard(0002);
        QLocalServer::removeServer(sock_path);
        {
            QLocalServer stale_server;
            QVERIFY(stale_server.listen(sock_path));
            const QByteArray encoded = QFile::encodeName(sock_path);
            QCOMPARE(::chmod(encoded.constData(), 0775), 0);
            // Leave a stale socket file on disk with old 0775 permissions.
            stale_server.close();
        }
        {
            QFile stale_file(sock_path);
            QVERIFY(stale_file.open(QIODevice::WriteOnly));
            stale_file.close();
            const QByteArray encoded = QFile::encodeName(sock_path);
            QCOMPARE(::chmod(encoded.constData(), 0775), 0);
        }

        // LocalPeer must take over cleanly and restrict the socket to owner
        // only (0700) even under umask 0002.
        LocalPeer server_peer(nullptr, app_id);
        QVERIFY(!server_peer.isClient());

        struct stat st{};
        const QByteArray encoded = QFile::encodeName(sock_path);
        QCOMPARE(::stat(encoded.constData(), &st), 0);
        QVERIFY(S_ISSOCK(st.st_mode));
        QCOMPARE(st.st_mode & 0777U, 0700U);

        LaunchCliTestDetail::EchoPeerResponder responder;
        connect(&server_peer, &LocalPeer::requestReceived, &responder,
                &LaunchCliTestDetail::EchoPeerResponder::onRequest);

        ApplicationMessage req;
        req.command = u"activate"_s;
        LaunchCliTestDetail::PeerRequestThread client(app_id, req.serialize(),
                                                      2000);
        client.start();
        QTRY_VERIFY_WITH_TIMEOUT(client.isFinished(), 3000);
        QVERIFY(client.wait());
        QCOMPARE(client.status(), LocalPeerRequestStatus::Ok);
    }
#endif
};

QTEST_GUILESS_MAIN(LaunchCliTest)

#include "LaunchCli_test.moc"
