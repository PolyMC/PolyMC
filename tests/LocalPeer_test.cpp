#include <QByteArray>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>

#include <LocalPeer.h>

using namespace Qt::StringLiterals;

namespace
{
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

        QSignalSpy received_spy(&server, &LocalPeer::messageReceived);
        const QByteArray payload =
            QByteArrayLiteral("{\"args\":{},\"command\":\"activate\"}");

        MessageSenderThread sender(client_id, payload, 5000);
        sender.start();

        QTRY_VERIFY2_WITH_TIMEOUT(sender.isFinished(),
                                  "Client sender thread timed out", 5000);
        sender.wait();

        QVERIFY(sender.isClient());
        QVERIFY(sender.wasSent());
        QTRY_COMPARE_WITH_TIMEOUT(received_spy.count(), 1, 2000);
        QCOMPARE(received_spy.takeFirst().at(0).toByteArray(), payload);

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
        const QString lock_path = QDir(QDir::tempPath()).absolutePath() +
                                  u'/' + app_id.toString() + u".lock"_s;

        // Clean release on destruction allows the next peer to become server
        {
            LocalPeer first(nullptr, app_id);
            QVERIFY(!first.isClient());
        }

        {
            LocalPeer second(nullptr, app_id);
            QVERIFY(!second.isClient());

            QSignalSpy received_spy(&second, &LocalPeer::messageReceived);
            const QByteArray payload = QByteArrayLiteral("after-release");
            MessageSenderThread sender(app_id, payload, 5000);
            sender.start();

            QTRY_VERIFY2_WITH_TIMEOUT(
                sender.isFinished(),
                "Client sender thread timed out after release", 5000);
            sender.wait();

            QVERIFY(sender.isClient());
            QVERIFY(sender.wasSent());
            QTRY_COMPARE_WITH_TIMEOUT(received_spy.count(), 1, 2000);
            QCOMPARE(received_spy.takeFirst().at(0).toByteArray(), payload);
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
};

QTEST_GUILESS_MAIN(LocalPeerTest)

#include "LocalPeer_test.moc"
