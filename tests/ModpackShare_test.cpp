// SPDX-License-Identifier: GPL-3.0-only

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QtConcurrentRun>
#include <QtEndian>

#include <atomic>
#include <vector>

#include <FileSystem.h>
#include <p2p/Iroh.h>
#include <p2p/ModpackShareManager.h>
#include <p2p/ModpackShareTask.h>

using namespace Qt::StringLiterals;

using Iroh::Network;

namespace
{
struct AbortOnProgress
{
    ModpackShareTask& share;

    void operator()(qint64 current) const
    {
        if (current > 0)
        {
            share.abort();
        }
    }
};

struct StatusCheck
{
    ModpackReceiveTask& task;
    QStringList& statuses;
    bool& consistent;

    void operator()(const QString& status) const
    {
        statuses.append(status);
        // Only says that it's downloading once the size is known
        if ((task.getTotalProgress() > 0) !=
            status.startsWith("Downloading"_L1))
        {
            consistent = false;
        }
    }
};

bool allOnline(const ModpackShareManager& manager)
{
    for (const auto& share : manager.shares())
    {
        if (share->state != ModpackShare::State::Online)
        {
            return false;
        }
    }
    return true;
}

bool sendTruncatedName(Iroh::Endpoint* host, const QByteArray& secret)
{
    Iroh::Connection connection;
    Iroh::SendStream send;
    Iroh::RecvStream recv;
    const std::atomic_bool cancelled = false;
    if (!host->accept(connection) ||
        connection_accept_bi(connection.ref(), send.ref(), recv.ref()) !=
            ENDPOINT_RESULT_OK ||
        Iroh::readExactly(recv, secret.size(), cancelled) != secret)
    {
        return false;
    }

    // Promises a 10-byte name, but ends the stream after 4 bytes
    QByteArray header(10, Qt::Uninitialized);
    qToBigEndian<quint64>(4, header.data());
    qToBigEndian<quint16>(10, header.data() + sizeof(quint64));
    if (!Iroh::write(send, header + "pack"_ba) ||
        send_stream_finish(send.release()) != ENDPOINT_RESULT_OK)
    {
        return false;
    }
    connection_closed(connection.release());
    return true;
}
}  // namespace

class ModpackShareTest : public QObject
{
    Q_OBJECT

    static constexpr int TIMEOUT_MS = 20000;

    QTemporaryDir m_dir;
    QString m_pack_path;
    QByteArray m_pack;

    // Returns the share code
    static QString startSharing(ModpackShareTask& task)
    {
        QSignalSpy ready(&task, &ModpackShareTask::shareCodeReady);
        task.start();
        if (ready.isEmpty() && !ready.wait(TIMEOUT_MS))
        {
            return {};
        }
        return ready.first().first().toString();
    }

    static bool stopSharing(ModpackShareTask& task)
    {
        QSignalSpy finished(&task, &Task::finished);
        task.abort();
        return task.isFinished() || finished.wait(TIMEOUT_MS);
    }

    QString outputPath(const QString& name) const
    {
        return FS::pathCombine(m_dir.path(), name);
    }

private Q_SLOTS:
    void initTestCase()
    {
        // Larger than iroh's buffers
        m_pack.resize(24 * 1024 * 1024 + 123);
        QRandomGenerator random(1);
        void* bytes = m_pack.data();
        random.fillRange(static_cast<quint32*>(bytes), m_pack.size() / 4);
        m_pack_path = outputPath(u"Päck 1.0.mrpack"_s);
        (void)FS::write(m_pack_path, m_pack);
    }

    void test_severalGuests()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        QSignalSpy downloads(&share, &ModpackShareTask::downloadsChanged);
        const QString code = startSharing(share);
        QVERIFY(!code.isEmpty());

        // Copied codes often have whitespace around them
        ModpackReceiveTask first(u" "_s + code + u"\n"_s,
                                 outputPath(u"first"_s), Network::Loopback);
        ModpackReceiveTask second(code, outputPath(u"second"_s),
                                  Network::Loopback);
        first.start();
        second.start();
        QTRY_VERIFY_WITH_TIMEOUT(first.isFinished() && second.isFinished(),
                                 TIMEOUT_MS);
        QVERIFY2(first.wasSuccessful(), qPrintable(first.failReason()));
        QVERIFY2(second.wasSuccessful(), qPrintable(second.failReason()));

        QCOMPARE(first.packName(), u"Päck 1.0.mrpack"_s);
        QVERIFY(FS::read(outputPath(u"first"_s)).valueOr({}) == m_pack);
        QVERIFY(FS::read(outputPath(u"second"_s)).valueOr({}) == m_pack);
        QVERIFY(!QFile::exists(outputPath(u"first.part"_s)));

        QTRY_COMPARE(downloads.last(), QVariantList({0, 2}));
        QVERIFY(stopSharing(share));
    }

    void test_wrongSecret()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        QSignalSpy downloads(&share, &ModpackShareTask::downloadsChanged);
        QString code = startSharing(share);
        QVERIFY(!code.isEmpty());
        // The secret is the last 26 characters
        QChar& character = code[code.size() - 26];
        character = character == u'a' ? u'b' : u'a';
        QVERIFY(isModpackShareCode(code));

        ModpackReceiveTask receive(code, outputPath(u"wrong"_s),
                                   Network::Loopback);
        receive.start();
        QTRY_VERIFY_WITH_TIMEOUT(receive.isFinished(), TIMEOUT_MS);
        QVERIFY(!receive.wasSuccessful());
        QVERIFY(!QFile::exists(outputPath(u"wrong"_s)));
        QVERIFY(stopSharing(share));
        QCoreApplication::processEvents();
        QVERIFY(downloads.isEmpty());
    }

    void test_hostBusy()
    {
        static constexpr int MAX_GUESTS = 8;
        static constexpr qsizetype HEADER_SIZE =
            sizeof(quint64) + sizeof(quint16);

        const QString pack_path = outputPath(u"busy-pack.mrpack"_s);
        const QByteArray pack("pack");
        (void)FS::write(pack_path, pack);

        const auto identity = ModpackShareIdentity::generate();
        ModpackShareTask share(pack_path, identity, Network::Loopback);
        QSignalSpy downloads(&share, &ModpackShareTask::downloadsChanged);
        const QString code = startSharing(share);
        QVERIFY(!code.isEmpty());

        const QByteArray ticket =
            "endpoint"_ba + code.chopped(26).mid(u"polymc"_s.size()).toLatin1();

        Iroh::Endpoint guests;
        QVERIFY(guests.bind(Network::Loopback, "polymc/modpack-share/0"_ba));
        std::vector<Iroh::Connection> connections;
        std::vector<Iroh::RecvStream> streams;
        const std::atomic_bool cancelled = false;
        for (int i = 0; i < MAX_GUESTS; i++)
        {
            Iroh::Address address;
            QVERIFY(address.parse(ticket));
            Iroh::Connection connection;
            Iroh::SendStream send;
            Iroh::RecvStream recv;
            QVERIFY(guests.connect(address, connection));
            QCOMPARE(
                connection_open_bi(connection.ref(), send.ref(), recv.ref()),
                ENDPOINT_RESULT_OK);
            QVERIFY(Iroh::write(send, identity.secret));
            QCOMPARE(send_stream_finish(send.release()), ENDPOINT_RESULT_OK);
            // Waiting for the header guarantees this guest holds a slot
            const auto header = Iroh::readExactly(recv, HEADER_SIZE, cancelled);
            QCOMPARE(header.size(), HEADER_SIZE);
            QCOMPARE(qFromBigEndian<quint64>(header.constData()),
                     static_cast<quint64>(pack.size()));
            connections.push_back(std::move(connection));
            streams.push_back(std::move(recv));
        }
        QTRY_VERIFY_WITH_TIMEOUT(
            !downloads.isEmpty() &&
                downloads.last() == QVariantList({MAX_GUESTS, 0}),
            TIMEOUT_MS);
        QCOMPARE(downloads.size(), MAX_GUESTS);

        const QString busy_path = outputPath(u"busy"_s);
        QElapsedTimer timer;
        timer.start();
        ModpackReceiveTask busy(code, busy_path, Network::Loopback);
        busy.setProgress(0, 0);
        busy.start();
        QTRY_VERIFY_WITH_TIMEOUT(busy.isFinished(), TIMEOUT_MS);
        qInfo() << "Busy guest failed after" << timer.elapsed() << "ms";
        QVERIFY(timer.elapsed() < 5000);
        QVERIFY(!busy.wasSuccessful());
        QCOMPARE(
            busy.failReason(),
            ModpackReceiveTask::tr(
                "The other computer is already sending the instance to as many "
                "people as it can. Try again later."));
        QCOMPARE(busy.getTotalProgress(), 0);
        QVERIFY(!QFile::exists(busy_path));
        QVERIFY(!QFile::exists(busy_path + u".part"_s));
        QCOMPARE(downloads.size(), MAX_GUESTS);

        // Free one slot and verify another guest can now download
        streams.pop_back();
        connection_close(connections.back().release());
        connections.pop_back();
        QTRY_COMPARE_WITH_TIMEOUT(downloads.last().first().toInt(),
                                  MAX_GUESTS - 1, TIMEOUT_MS);
        QCOMPARE(downloads.size(), MAX_GUESTS + 1);
        const int completed_before = downloads.last().at(1).toInt();

        const QString retry_path = outputPath(u"after-busy"_s);
        ModpackReceiveTask retry(code, retry_path, Network::Loopback);
        retry.start();
        QTRY_VERIFY_WITH_TIMEOUT(retry.isFinished(), TIMEOUT_MS);
        QVERIFY2(retry.wasSuccessful(), qPrintable(retry.failReason()));
        QCOMPARE(FS::read(retry_path).valueOr({}), pack);
        QVERIFY(!QFile::exists(retry_path + u".part"_s));
        QTRY_COMPARE(downloads.last(),
                     QVariantList({MAX_GUESTS - 1, completed_before + 1}));

        QVERIFY(stopSharing(share));
    }

    void test_truncatedName()
    {
        Iroh::Endpoint host;
        QVERIFY(host.bind(Network::Loopback, "polymc/modpack-share/0"_ba));
        Iroh::Address address;
        QVERIFY(host.address(address));
        const QByteArray secret(16, 's');
        const QString code =
            QString::fromLatin1(address.toTicket() + secret.toHex());

        auto server = QtConcurrent::run(&sendTruncatedName, &host, secret);
        const QString output = outputPath(u"truncated-name"_s);
        ModpackReceiveTask receive(code, output, Network::Loopback);
        receive.setProgress(0, 0);
        receive.start();
        QTRY_VERIFY_WITH_TIMEOUT(receive.isFinished(), TIMEOUT_MS);
        QVERIFY(server.result());
        QVERIFY(!receive.wasSuccessful());
        QCOMPARE(receive.failReason(),
                 ModpackReceiveTask::tr("The connection was lost."));
        QCOMPARE(receive.getTotalProgress(), 0);
        QVERIFY(!QFile::exists(output));
        QVERIFY(!QFile::exists(output + u".part"_s));
    }

    void test_invalidCode()
    {
        for (const auto& code :
             {u""_s, u"hello"_s, u"0123456789abcdef0123456789abcdef"_s})
        {
            ModpackReceiveTask receive(code, outputPath(u"invalid"_s),
                                       Network::Loopback);
            receive.start();
            QTRY_VERIFY_WITH_TIMEOUT(receive.isFinished(), TIMEOUT_MS);
            QVERIFY(!receive.wasSuccessful());
        }
    }

    void test_missingPack()
    {
        ModpackShareTask share(outputPath(u"missing"_s),
                               ModpackShareIdentity::generate(),
                               Network::Loopback);
        share.start();
        QTRY_VERIFY_WITH_TIMEOUT(share.isFinished(), TIMEOUT_MS);
        QCOMPARE(share.getState(), Task::State::Failed);
    }

    // Nobody ever connects
    void test_abortSharing_data()
    {
        QTest::addColumn<bool>("loopback");
        QTest::newRow("loopback") << true;
        QTest::newRow("all interfaces") << false;
    }
    void test_abortSharing()
    {
        QFETCH(bool, loopback);
        ModpackShareTask share(
            m_pack_path, ModpackShareIdentity::generate(),
            loopback ? Network::Loopback : Network::Internet);
        QVERIFY(!startSharing(share).isEmpty());
        QElapsedTimer timer;
        timer.start();
        QVERIFY(stopSharing(share));
        QCOMPARE(share.getState(), Task::State::AbortedByUser);
        qInfo() << "Stopped after" << timer.elapsed() << "ms";
        QVERIFY(timer.elapsed() < 5000);
    }

    void test_abortBeforeReady()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        share.start();
        QVERIFY(stopSharing(share));
        QCOMPARE(share.getState(), Task::State::AbortedByUser);
    }

    void test_destroyWhileSharing()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        QVERIFY(!startSharing(share).isEmpty());
    }

    void test_hostStopsDuringDownload()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        const QString code = startSharing(share);
        ModpackReceiveTask receive(code, outputPath(u"stopped"_s),
                                   Network::Loopback);
        connect(&receive, &Task::progress, &share, AbortOnProgress{share});
        receive.start();
        QTRY_VERIFY_WITH_TIMEOUT(share.isFinished() && receive.isFinished(),
                                 TIMEOUT_MS);
        // It may have been done already
        QCOMPARE(QFile::exists(outputPath(u"stopped"_s)),
                 receive.wasSuccessful());
        QVERIFY(!QFile::exists(outputPath(u"stopped.part"_s)));
    }

    void test_receiveProgress()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        const QString code = startSharing(share);
        ModpackReceiveTask receive(code, outputPath(u"progress"_s),
                                   Network::Loopback);
        QStringList statuses;
        bool consistent = true;
        connect(&receive, &Task::status, this,
                StatusCheck{receive, statuses, consistent});
        QSignalSpy details(&receive, &Task::details);
        // The default total isn't 0
        receive.setProgress(0, 0);
        receive.start();
        QTRY_VERIFY_WITH_TIMEOUT(receive.isFinished(), TIMEOUT_MS);
        QVERIFY(receive.wasSuccessful());
        QVERIFY(consistent);
        QCOMPARE(statuses.size(), 2);
        QCOMPARE(receive.getProgress(), receive.getTotalProgress());
        QVERIFY(details.size() >= 2);
        QVERIFY(details.first().first().toString().contains(u" / "_s));
        QVERIFY(details.last().first().toString().isEmpty());
        QVERIFY(stopSharing(share));
    }

    void test_abortReceiving()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        const QString code = startSharing(share);
        ModpackReceiveTask receive(code, outputPath(u"aborted"_s),
                                   Network::Loopback);
        receive.start();
        receive.abort();
        QCOMPARE(receive.getState(), Task::State::AbortedByUser);
        QTRY_VERIFY(!QFile::exists(outputPath(u"aborted.part"_s)));
        QVERIFY(!QFile::exists(outputPath(u"aborted"_s)));
        QVERIFY(stopSharing(share));
    }

    void test_shareCodes()
    {
        ModpackShareTask share(m_pack_path, ModpackShareIdentity::generate(),
                               Network::Loopback);
        const QString code = startSharing(share);
        QVERIFY(code.startsWith(u"polymc"_s));
        QVERIFY(isModpackShareCode(code));
        QVERIFY(isModpackShareCode(u" "_s + code + u"\n"_s));
        QVERIFY(!isModpackShareCode(code.chopped(1)));
        QVERIFY(!isModpackShareCode(u"https://example.com/pack.zip"_s));
        QVERIFY(!isModpackShareCode(u""_s));
        QVERIFY(stopSharing(share));
    }

    // From before they started with "polymc"
    void test_oldShareCode()
    {
        const auto identity = ModpackShareIdentity::generate();
        ModpackShareTask share(m_pack_path, identity, Network::Loopback);
        const QString code = startSharing(share);
        const QString old_code =
            u"endpoint"_s + code.chopped(26).mid(u"polymc"_s.size()) +
            QString::fromLatin1(identity.secret.toHex());
        QVERIFY(isModpackShareCode(old_code));

        ModpackReceiveTask receive(old_code, outputPath(u"old"_s),
                                   Network::Loopback);
        receive.start();
        QTRY_VERIFY_WITH_TIMEOUT(receive.isFinished(), TIMEOUT_MS);
        QVERIFY2(receive.wasSuccessful(), qPrintable(receive.failReason()));
        QVERIFY(FS::read(outputPath(u"old"_s)).valueOr({}) == m_pack);
        QVERIFY(stopSharing(share));
    }

    // Internet codes don't contain addresses, so they stay the same
    void test_managerResumesPermanentShares()
    {
        const QString folder = outputPath(u"shares"_s);

        QString permanent_id;
        QString permanent_code;
        QString temporary_path;
        {
            ModpackShareManager manager(folder, Network::Internet);
            manager.load();
            const auto path = manager.createPackPath(u"pack.mrpack"_s);
            (void)FS::write(path, "permanent");
            permanent_id = manager.add(path, u"Permanent"_s, true);
            temporary_path = manager.createPackPath(u"pack.mrpack"_s);
            (void)FS::write(temporary_path, "temporary");
            manager.add(temporary_path, u"Temporary"_s, false);
            QCOMPARE(manager.shares().size(), size_t(2));
            QTRY_VERIFY_WITH_TIMEOUT(allOnline(manager), TIMEOUT_MS);
            permanent_code = manager.shares()[0]->code;
            QCOMPARE(permanent_code.size(), 87);
            QVERIFY(permanent_code != manager.shares()[1]->code);
        }
        QVERIFY(!QFile::exists(temporary_path));

        // As if the launcher crashed
        (void)FS::write(temporary_path, "temporary");
        ModpackShareManager manager(folder, Network::Internet);
        manager.load();
        QVERIFY(!QFile::exists(temporary_path));
        QCOMPARE(manager.shares().size(), size_t(1));
        QCOMPARE(manager.shares()[0]->name, u"Permanent"_s);
        QTRY_VERIFY_WITH_TIMEOUT(allOnline(manager), TIMEOUT_MS);
        QCOMPARE(manager.shares()[0]->code, permanent_code);

        manager.remove(permanent_id);
        QVERIFY(manager.shares().empty());
        QTRY_VERIFY_WITH_TIMEOUT(
            !QFile::exists(FS::pathCombine(folder, permanent_id)), TIMEOUT_MS);
        ModpackShareManager after_removal(folder, Network::Internet);
        after_removal.load();
        QVERIFY(after_removal.shares().empty());
    }

    // Doesn't delete packs when it can't tell which ones are shared
    void test_managerKeepsPacksOfBrokenIndex()
    {
        const QString folder = outputPath(u"broken"_s);
        QString path;
        {
            ModpackShareManager manager(folder, Network::Loopback);
            path = manager.createPackPath(u"pack.mrpack"_s);
        }
        (void)FS::write(path, "pack");
        (void)FS::write(FS::pathCombine(folder, u"shares.json"_s), "{");
        ModpackShareManager manager(folder, Network::Loopback);
        manager.load();
        QVERIFY(QFile::exists(path));
    }
};

QTEST_GUILESS_MAIN(ModpackShareTest)

#include "ModpackShare_test.moc"
