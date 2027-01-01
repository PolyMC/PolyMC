#include <QByteArray>
#include <QCoreApplication>
#include <QDataStream>
#include <QDeadlineTimer>
#include <QDir>
#include <QFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <LocalPeer.h>

using namespace Qt::StringLiterals;

namespace
{
class RequestRecorder : public QObject
{
    Q_OBJECT
public:
    QList<QByteArray> m_messages;

public Q_SLOTS:
    void onRequest(const QByteArray& message, QByteArray* /*reply*/)
    {
        m_messages.append(message);
    }
};

class WriteAndImmediateCloseThread : public QThread
{
public:
    WriteAndImmediateCloseThread(QString socket_name, QByteArray payload)
        : m_socket_name(std::move(socket_name)), m_payload(std::move(payload))
    {
    }

    ~WriteAndImmediateCloseThread() override
    {
        wait();
    }

    bool wrote() const noexcept
    {
        return m_wrote;
    }

protected:
    void run() override
    {
        QLocalSocket socket;
        socket.connectToServer(m_socket_name);
        if (!socket.waitForConnected(2000))
        {
            return;
        }
        QDataStream ds(&socket);
        ds.writeBytes(m_payload.constData(),
                      static_cast<uint>(m_payload.size()));
        socket.flush();
        QDeadlineTimer deadline(2000);
        while (socket.bytesToWrite() > 0)
        {
            const qint64 remaining = deadline.remainingTime();
            if (remaining <= 0 ||
                !socket.waitForBytesWritten(static_cast<int>(remaining)))
            {
                return;
            }
        }
        m_wrote = (ds.status() == QDataStream::Ok &&
                   socket.bytesToWrite() == 0 &&
                   socket.state() == QLocalSocket::ConnectedState &&
                   socket.error() == QLocalSocket::UnknownSocketError);
        // Close immediately without waiting for ack to exercise server-side
        // disconnect-before-dispatch handling.
        socket.disconnectFromServer();
    }

private:
    QString m_socket_name;
    QByteArray m_payload;
    bool m_wrote = false;
};
class MessageSenderThread : public QThread
{
public:
    MessageSenderThread(const ApplicationId& app_id, const QByteArray& payload,
                        int timeout_ms)
        : m_app_id(app_id), m_payload(payload), m_timeout_ms(timeout_ms)
    {
    }

    ~MessageSenderThread() override
    {
        wait();
    }

    bool isClient() const
    {
        return m_is_client;
    }

    bool wasSent() const
    {
        return m_sent;
    }

protected:
    void run() override
    {
        LocalPeer client(nullptr, m_app_id);
        m_is_client = client.isClient();
        if (m_is_client)
        {
            m_sent = client.sendMessageWithStatus(m_payload, m_timeout_ms) ==
                     LocalPeer::SendStatus::Delivered;
        }
    }

private:
    ApplicationId m_app_id;
    QByteArray m_payload;
    int m_timeout_ms = 5000;
    bool m_is_client = false;
    bool m_sent = false;
};
}  // namespace

class LocalPeerTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_fromPathNormalization()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString data_dir = root.path() + u"/data"_s;
        const QString sub_dir = data_dir + u"/sub"_s;
        QVERIFY(QDir().mkpath(sub_dir));

        const ApplicationId base_id = ApplicationId::fromPath(data_dir);
        QVERIFY(base_id.toString().startsWith(u"qtsingleapp-"_s));

        const ApplicationId trailing_slash_id =
            ApplicationId::fromPath(data_dir + u'/');
        QCOMPARE(trailing_slash_id.toString(), base_id.toString());

        const ApplicationId dotdot_id =
            ApplicationId::fromPath(data_dir + u"/sub/.."_s);
        QCOMPARE(dotdot_id.toString(), base_id.toString());

#if defined(Q_OS_UNIX)
        const QString link_path = root.path() + u"/data_link"_s;
        QVERIFY(QFile::link(data_dir, link_path));
        const ApplicationId symlink_id = ApplicationId::fromPath(link_path);
        QCOMPARE(symlink_id.toString(), base_id.toString());
#endif

        // Nonexistent path fallback via QDir::cleanPath(absoluteFilePath())
        const QString missing_dir = root.path() + u"/missing_data"_s;
        const ApplicationId missing_id = ApplicationId::fromPath(missing_dir);
        const ApplicationId missing_trailing_id =
            ApplicationId::fromPath(missing_dir + u'/');
        const ApplicationId missing_dotdot_id =
            ApplicationId::fromPath(data_dir + u"/../missing_data"_s);
        QCOMPARE(missing_trailing_id.toString(), missing_id.toString());
        QCOMPARE(missing_dotdot_id.toString(), missing_id.toString());
        QVERIFY(missing_id.toString() != base_id.toString());

#if defined(Q_OS_WIN)
        QCOMPARE(ApplicationId::fromPath(data_dir.toUpper()).toString(),
                 ApplicationId::fromPath(data_dir.toLower()).toString());
        QCOMPARE(ApplicationId::fromPath(missing_dir.toUpper()).toString(),
                 ApplicationId::fromPath(missing_dir.toLower()).toString());
#endif

        // Empty path should hash deterministically and not alias CWD
        const ApplicationId empty_null_id = ApplicationId::fromPath(QString());
        const ApplicationId empty_str_id = ApplicationId::fromPath(u""_s);
        const ApplicationId cwd_id =
            ApplicationId::fromPath(QDir::currentPath());
        QCOMPARE(empty_null_id.toString(), empty_str_id.toString());
        QVERIFY(empty_null_id.toString().startsWith(u"qtsingleapp-"_s));
        QVERIFY(empty_null_id.toString() != cwd_id.toString());

        // Distinct data directories must produce distinct IDs
        const QString other_dir = root.path() + u"/other"_s;
        QVERIFY(QDir().mkpath(other_dir));
        const ApplicationId other_id = ApplicationId::fromPath(other_dir);
        QVERIFY(other_id.toString() != base_id.toString());
    }

    void test_sameDataDirContentionAndMessageDelivery()
    {
        QTemporaryDir root;
        QVERIFY(root.isValid());

        const QString data_dir = root.path() + u"/data"_s;
        const QString sub_dir = data_dir + u"/nested"_s;
        QVERIFY(QDir().mkpath(sub_dir));

        const ApplicationId server_id = ApplicationId::fromPath(data_dir);
        const ApplicationId client_id =
            ApplicationId::fromPath(data_dir + u"/nested/.."_s);
        QCOMPARE(client_id.toString(), server_id.toString());

        LocalPeer server(nullptr, server_id);
        QVERIFY(!server.isClient());

        RequestRecorder recorder;
        QObject::connect(&server, &LocalPeer::requestReceived, &recorder,
                         &RequestRecorder::onRequest);
        const QByteArray payload =
            QByteArrayLiteral("{\"args\":{},\"command\":\"activate\"}");

        MessageSenderThread sender(client_id, payload, 5000);
        sender.start();

        QTRY_VERIFY2_WITH_TIMEOUT(sender.isFinished(),
                                  "Client sender thread timed out", 5000);
        sender.wait();

        QVERIFY(sender.isClient());
        QVERIFY(sender.wasSent());
        QTRY_COMPARE_WITH_TIMEOUT(recorder.m_messages.size(), 1, 2000);
        QCOMPARE(recorder.m_messages.first(), payload);

        // Client disconnecting immediately after writing a complete message
        // must not cause the server to drop the queued request.
        const QByteArray fire_and_forget =
            QByteArrayLiteral("{\"args\":{},\"command\":\"fire-and-forget\"}");
        WriteAndImmediateCloseThread fast_close(server.socketPath(),
                                                fire_and_forget);
        fast_close.start();
        QTRY_VERIFY2_WITH_TIMEOUT(fast_close.isFinished(),
                                  "Fast-close sender thread timed out", 5000);
        fast_close.wait();
        QVERIFY(fast_close.wrote());
        QTRY_COMPARE_WITH_TIMEOUT(recorder.m_messages.size(), 2, 2000);
        QCOMPARE(recorder.m_messages.at(1), fire_and_forget);

#if defined(Q_OS_UNIX)
        const QString link_path = root.path() + u"/data_symlink"_s;
        QVERIFY(QFile::link(data_dir, link_path));
        LocalPeer symlink_peer(nullptr, ApplicationId::fromPath(link_path));
        QVERIFY(symlink_peer.isClient());
#endif
    }

    void test_distinctDataDirsRunConcurrently()
    {
        QTemporaryDir dir1;
        QTemporaryDir dir2;
        QVERIFY(dir1.isValid());
        QVERIFY(dir2.isValid());

        const ApplicationId id1 = ApplicationId::fromPath(dir1.path());
        const ApplicationId id2 = ApplicationId::fromPath(dir2.path());
        QVERIFY(id1.toString() != id2.toString());

        LocalPeer peer1(nullptr, id1);
        LocalPeer peer2(nullptr, id2);

        QVERIFY(!peer1.isClient());
        QVERIFY(!peer2.isClient());
    }

    void test_cleanReleaseAndStaleLockRecovery()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        const ApplicationId app_id = ApplicationId::fromPath(dir.path());
        QString lock_path;

        // Clean release on destruction allows the next peer to become server
        {
            LocalPeer first(nullptr, app_id);
            lock_path = first.lockPath();
            QVERIFY(!first.isClient());
        }

        {
            LocalPeer second(nullptr, app_id);
            QVERIFY(!second.isClient());

            RequestRecorder recorder;
            QObject::connect(&second, &LocalPeer::requestReceived, &recorder,
                             &RequestRecorder::onRequest);
            const QByteArray payload = QByteArrayLiteral("after-release");
            MessageSenderThread sender(app_id, payload, 5000);
            sender.start();

            QTRY_VERIFY2_WITH_TIMEOUT(
                sender.isFinished(),
                "Client sender thread timed out after release", 5000);
            sender.wait();

            QVERIFY(sender.isClient());
            QVERIFY(sender.wasSent());
            QTRY_COMPARE_WITH_TIMEOUT(recorder.m_messages.size(), 1, 2000);
            QCOMPARE(recorder.m_messages.first(), payload);
        }

        // Empty/corrupt unheld stale lock file is recovered
        {
            QFile stale_empty(lock_path);
            QVERIFY(stale_empty.open(QIODevice::WriteOnly |
                                     QIODevice::Truncate));
            stale_empty.close();
        }
        {
            LocalPeer recovered(nullptr, app_id);
            QVERIFY(!recovered.isClient());
        }

        // Unheld stale lock file matching current PID is recovered
        {
            QFile stale_pid(lock_path);
            QVERIFY(stale_pid.open(QIODevice::WriteOnly |
                                   QIODevice::Truncate));
            const QByteArray content =
                QByteArray::number(QCoreApplication::applicationPid()) +
                QByteArrayLiteral("\nLocalPeerTest\nlocalhost\n");
            QCOMPARE(stale_pid.write(content), content.size());
            stale_pid.close();
        }
        {
            LocalPeer recovered(nullptr, app_id);
            QVERIFY(!recovered.isClient());
        }
    }

#if defined(Q_OS_WIN)
    void test_windowsRefusesSquattedPipe()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const ApplicationId app_id = ApplicationId::fromPath(dir.path());

        // Pre-create a named pipe on the same name without holding the lock
        // file, simulating a squatter. LocalPeer::isClient() must refuse to
        // attach to the existing pipe via FILE_FLAG_FIRST_PIPE_INSTANCE.
        QLocalServer squatter;
        QVERIFY(squatter.listen(app_id.toString()));

        LocalPeer victim(nullptr, app_id);
        QVERIFY(!victim.isClient());

        RequestRecorder recorder;
        QObject::connect(&victim, &LocalPeer::requestReceived, &recorder,
                         &RequestRecorder::onRequest);

        // A client connecting to the pipe must hit the squatter (not victim),
        // confirming victim never opened a listener on the squatted pipe.
        QLocalSocket probe;
        probe.connectToServer(app_id.toString());
        QVERIFY(probe.waitForConnected(1000));
        QVERIFY(squatter.waitForNewConnection(1000));
        QCoreApplication::processEvents();
        QCOMPARE(recorder.m_messages.size(), 0);
        probe.abort();
    }
#endif
};

QTEST_GUILESS_MAIN(LocalPeerTest)

#include "LocalPeer_test.moc"
