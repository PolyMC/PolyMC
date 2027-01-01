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

#include "Application.h"
#include "InstanceList.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"
#include "tasks/Task.h"

#include <LocalPeer.h>

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QDataStream>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

struct DirEntrySnapshot
{
    QString m_rel_path;
    bool m_is_dir = false;
    qint64 m_mtime_ms = 0;
    QByteArray m_content;

    bool operator==(const DirEntrySnapshot& other) const = default;
};

bool compareSnapshotEntry(const DirEntrySnapshot& lhs,
                          const DirEntrySnapshot& rhs)
{
    return lhs.m_rel_path < rhs.m_rel_path;
}

QList<DirEntrySnapshot> snapshotDirectory(const QString& root_path)
{
    QList<DirEntrySnapshot> entries;
    const QDir root(root_path);
    QDirIterator it(root_path,
                    QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext())
    {
        const QString full = it.next();
        const QFileInfo info(full);
        DirEntrySnapshot snap;
        snap.m_rel_path = root.relativeFilePath(full);
        snap.m_is_dir = info.isDir();
        snap.m_mtime_ms = info.lastModified().toMSecsSinceEpoch();
        if (!snap.m_is_dir)
        {
            QFile file(full);
            if (file.open(QIODevice::ReadOnly))
            {
                snap.m_content = file.readAll();
            }
        }
        entries.append(std::move(snap));
    }
    std::sort(entries.begin(), entries.end(), compareSnapshotEntry);
    return entries;
}

bool writeFileWithPastMtime(const QString& path, const QByteArray& content)
{
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath()))
    {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    if (file.write(content) != content.size())
    {
        return false;
    }
    file.flush();
    const QDateTime past = QDateTime::fromSecsSinceEpoch(1700000000);
    file.setFileTime(past, QFileDevice::FileModificationTime);
    file.close();
    return true;
}

bool populateSampleDataDir(const QString& dir_path)
{
    if (!writeFileWithPastMtime(
            dir_path + u"/polymc.cfg"_s,
            QByteArray("[General]\n"
                       "Language=en\n"
                       "PastebinURL=https://example.com/paste\n"
                       "CFKeyOverride=legacy-key\n")))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            dir_path + u"/accounts.json"_s,
            QByteArray("{\"accounts\":[],\"formatVersion\":999}\n")))
    {
        return false;
    }
    if (!writeFileWithPastMtime(dir_path + u"/metacache"_s,
                                QByteArray("sentinel-metacache-bytes")))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            dir_path + u"/instances/demo/instance.cfg"_s,
            QByteArray("[General]\nname=Demo Instance\n")))
    {
        return false;
    }
    return true;
}

class StdoutCapture
{
public:
    StdoutCapture()
    {
        if (!m_file.open())
        {
            return;
        }
        std::fflush(stdout);
#ifdef Q_OS_WIN
        m_saved_fd = _dup(_fileno(stdout));
        _dup2(m_file.handle(), _fileno(stdout));
#else
        m_saved_fd = ::dup(STDOUT_FILENO);
        ::dup2(m_file.handle(), STDOUT_FILENO);
#endif
    }

    ~StdoutCapture()
    {
        restore();
    }

    QByteArray readAll()
    {
        restore();
        m_file.seek(0);
        return m_file.readAll();
    }

private:
    void restore()
    {
        if (m_saved_fd < 0)
        {
            return;
        }
        std::fflush(stdout);
#ifdef Q_OS_WIN
        _dup2(m_saved_fd, _fileno(stdout));
        _close(m_saved_fd);
#else
        ::dup2(m_saved_fd, STDOUT_FILENO);
        ::close(m_saved_fd);
#endif
        m_saved_fd = -1;
    }

    QTemporaryFile m_file;
    int m_saved_fd = -1;
};

struct ArgvBuilder
{
    std::vector<QByteArray> m_storage;
    std::vector<char*> m_ptrs;
    int m_argc = 0;

    explicit ArgvBuilder(const QStringList& args)
    {
        m_storage.reserve(static_cast<size_t>(args.size()));
        m_ptrs.reserve(static_cast<size_t>(args.size()));
        for (const QString& arg : args)
        {
            m_storage.push_back(arg.toLocal8Bit());
            m_ptrs.push_back(m_storage.back().data());
        }
        m_argc = static_cast<int>(m_ptrs.size());
    }
};

class ReadOnlyProbeCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit ReadOnlyProbeCommand(bool* saw_demo, QObject* parent = nullptr)
        : Command(parent), m_saw_demo(saw_demo)
    {
    }

    QString group() const override { return u"probe"_s; }
    QString summary() const override { return u"Read-only subsystem probe"_s; }
    bool changesData() const noexcept override { return false; }

    void start(const Cli::Context& context) override
    {
        if (context.m_app && context.m_app->instances())
        {
            const InstancePtr inst =
                context.m_app->instances()->getInstanceById(u"demo"_s);
            if (inst)
            {
                inst->loadSpecificSettings();
                if (m_saw_demo)
                {
                    *m_saw_demo = true;
                }
            }
        }
        finish(Cli::ExitCode::Success);
    }

private:
    bool* m_saw_demo = nullptr;
};

class SilentFailCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit SilentFailCommand(QObject* parent = nullptr) : Command(parent) {}

    QString group() const override { return u"silentfail"_s; }
    QString summary() const override { return u"Fail without writeError"_s; }
    bool changesData() const noexcept override { return false; }
    bool needsLauncherSubsystems() const noexcept override { return false; }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        finish(Cli::ExitCode::NetworkFailure);
    }
};

class ForwardingTestCommand : public Cli::Command
{
    Q_OBJECT

public:
    ForwardingTestCommand(bool* had_subsystems, QObject* parent = nullptr)
        : Command(parent), m_had_subsystems(had_subsystems)
    {
    }

    QString group() const override { return u"fwd"_s; }
    QString summary() const override { return u"Test forwarding command"_s; }
    QList<Cli::ArgSpec> arguments() const override
    {
        return {{u"id"_s, u"Instance ID"_s, true, false}};
    }
    bool changesData() const noexcept override { return true; }
    bool supportsForwarding() const noexcept override { return true; }

    std::optional<ApplicationMessage> buildForwardMessage(
        const Cli::Context& context) const override
    {
        if (!context.m_app || !context.m_app->instances() ||
            !context.m_app->accounts())
        {
            if (m_had_subsystems)
            {
                *m_had_subsystems = false;
            }
            return std::nullopt;
        }
        if (m_had_subsystems)
        {
            *m_had_subsystems = true;
        }
        const QString id = context.m_args.m_positional.value(0);
        if (!context.m_app->instances()->getInstanceById(id))
        {
            context.m_output->writeError(
                Cli::ExitCode::NotFound,
                u"Instance '%1' not found."_s.arg(id));
            return std::nullopt;
        }
        ApplicationMessage msg;
        msg.command = u"launch"_s;
        msg.args.insert(u"id"_s, id);
        return msg;
    }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        finish(Cli::ExitCode::Success);
    }

private:
    bool* m_had_subsystems = nullptr;
};

class PeerMessageCollector : public QObject
{
    Q_OBJECT

public:
    explicit PeerMessageCollector(QObject* parent = nullptr) : QObject(parent)
    {
    }

    QList<QByteArray> messages() const
    {
        QMutexLocker locker(&m_mutex);
        return m_messages;
    }

public Q_SLOTS:
    void onMessage(const QByteArray& msg)
    {
        QMutexLocker locker(&m_mutex);
        m_messages.append(msg);
    }

private:
    mutable QMutex m_mutex;
    QList<QByteArray> m_messages;
};

class PeerServerThread : public QThread
{
public:
    explicit PeerServerThread(const ApplicationId& app_id) : m_app_id(app_id) {}

    bool waitUntilReady()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_is_server;
    }

    QList<QByteArray> receivedMessages() const
    {
        return m_received;
    }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        PeerMessageCollector collector;
        QObject::connect(&peer, &LocalPeer::messageReceived, &collector,
                         &PeerMessageCollector::onMessage);
        const bool is_server = !peer.isClient();
        {
            QMutexLocker locker(&m_mutex);
            m_is_server = is_server;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (is_server)
        {
            exec();
        }
        m_received = collector.messages();
    }

private:
    ApplicationId m_app_id;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_is_server = false;
    QList<QByteArray> m_received;
};

class PeerSenderThread : public QThread
{
public:
    PeerSenderThread(const ApplicationId& app_id, QByteArray payload,
                     int timeout_ms)
        : m_app_id(app_id),
          m_payload(std::move(payload)),
          m_timeout_ms(timeout_ms)
    {
    }

    bool sent() const noexcept { return m_sent; }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        m_sent = peer.sendMessageWithStatus(m_payload, m_timeout_ms) ==
                 LocalPeer::SendStatus::Delivered;
    }

private:
    ApplicationId m_app_id;
    QByteArray m_payload;
    int m_timeout_ms = 0;
    bool m_sent = false;
};

class WizardDriver : public QObject
{
    Q_OBJECT

public:
    WizardDriver(Application* app, const ApplicationId& app_id,
                 QByteArray message)
        : m_app(app), m_sender(app_id, std::move(message), 3000)
    {
    }

    bool messageSent() const noexcept { return m_sender.sent(); }

    void start()
    {
        QTimer::singleShot(50, this, &WizardDriver::sendWhileWizardOpen);
    }

private Q_SLOTS:
    void sendWhileWizardOpen()
    {
        m_sender.start();
        QTimer::singleShot(50, this, &WizardDriver::pollSenderDone);
    }

    void pollSenderDone()
    {
        if (!m_sender.isFinished())
        {
            QTimer::singleShot(50, this, &WizardDriver::pollSenderDone);
            return;
        }
        m_sender.wait();
        // Let the queued signal reach Application::messageReceived while
        // the wizard is still open, then close the wizard.
        QTimer::singleShot(100, this, &WizardDriver::closeWizard);
    }

    void closeWizard()
    {
        const auto widgets = QApplication::topLevelWidgets();
        for (QWidget* widget : widgets)
        {
            if (auto* dlg = qobject_cast<QDialog*>(widget))
            {
                dlg->accept();
            }
        }
        QTimer::singleShot(250, this, &WizardDriver::finishQuit);
    }

    void finishQuit()
    {
        m_app->closeAllWindows();
        QCoreApplication::exit(0);
    }

private:
    Application* m_app = nullptr;
    PeerSenderThread m_sender;
};

int runApp(const QStringList& args, std::unique_ptr<Cli::Registry> registry)
{
    const QString saved_cwd = QDir::currentPath();
    ArgvBuilder argv(args);
    int code = -1;
    {
        Application app(argv.m_argc, argv.m_ptrs.data(), std::move(registry));
        if (app.status() == Application::StartingUp ||
            app.status() == Application::Initialized)
        {
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            const int exec_code = app.exec();
            code = exec_code != 0 ? exec_code : app.exitCode();
        }
        else
        {
            code = app.exitCode();
        }
    }
    QDir::setCurrent(saved_cwd);
    return code;
}

bool test_readOnlyDataFolderUntouched()
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !populateSampleDataDir(tmp.path()))
    {
        std::fprintf(stderr, "FAIL: could not prepare sample data dir\n");
        return false;
    }

    const QList<DirEntrySnapshot> before = snapshotDirectory(tmp.path());

    bool saw_demo = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<ReadOnlyProbeCommand>(&saw_demo));

    const int rc =
        runApp({u"polymc"_s, u"-d"_s, tmp.path(), u"probe"_s}, std::move(reg));
    const QList<DirEntrySnapshot> after = snapshotDirectory(tmp.path());

    if (rc != 0 || !saw_demo)
    {
        std::fprintf(stderr,
                     "FAIL [readOnlyDataFolderUntouched]: rc=%d saw_demo=%d\n",
                     rc, saw_demo ? 1 : 0);
        return false;
    }
    if (before != after)
    {
        std::fprintf(stderr,
                     "FAIL [readOnlyDataFolderUntouched]: data folder changed "
                     "(before=%zu entries, after=%zu entries)\n",
                     static_cast<size_t>(before.size()),
                     static_cast<size_t>(after.size()));
        for (const auto& entry : after)
        {
            std::fprintf(stderr, "  after: %s (dir=%d mtime=%lld len=%zu)\n",
                         qPrintable(entry.m_rel_path), entry.m_is_dir ? 1 : 0,
                         entry.m_mtime_ms,
                         static_cast<size_t>(entry.m_content.size()));
        }
        return false;
    }
    std::fprintf(stderr, "PASS [readOnlyDataFolderUntouched]\n");
    return true;
}

bool test_readOnlyMissingDataDirExits3()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString missing_dir = tmp.path() + u"/does-not-exist"_s;

    bool saw_demo = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<ReadOnlyProbeCommand>(&saw_demo));

    StdoutCapture capture;
    const int rc = runApp(
        {u"polymc"_s, u"-d"_s, missing_dir, u"--json"_s, u"probe"_s},
        std::move(reg));
    const QByteArray out = capture.readAll();

    if (rc != Cli::toInt(Cli::ExitCode::NotFound))
    {
        std::fprintf(
            stderr,
            "FAIL [readOnlyMissingDataDirExits3]: expected rc=3, got %d\n", rc);
        return false;
    }
    if (QFileInfo::exists(missing_dir))
    {
        std::fprintf(stderr,
                     "FAIL [readOnlyMissingDataDirExits3]: missing dir was "
                     "created\n");
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
    if (err.error != QJsonParseError::NoError ||
        doc.object().value("error"_L1).toObject().value("code"_L1).toString() !=
            "not-found"_L1)
    {
        std::fprintf(stderr,
                     "FAIL [readOnlyMissingDataDirExits3]: bad JSON: %s\n",
                     out.constData());
        return false;
    }
    std::fprintf(stderr, "PASS [readOnlyMissingDataDirExits3]\n");
    return true;
}

bool test_jsonSilentFailureFallback()
{
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<SilentFailCommand>());

    StdoutCapture capture;
    const int rc = runApp({u"polymc"_s, u"--json"_s, u"silentfail"_s},
                          std::move(reg));
    const QByteArray out = capture.readAll();

    if (rc != Cli::toInt(Cli::ExitCode::NetworkFailure))
    {
        std::fprintf(
            stderr,
            "FAIL [jsonSilentFailureFallback]: expected rc=4, got %d\n", rc);
        return false;
    }
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
    if (err.error != QJsonParseError::NoError)
    {
        std::fprintf(stderr,
                     "FAIL [jsonSilentFailureFallback]: stdout not valid JSON "
                     "(len=%zu): %s\n",
                     static_cast<size_t>(out.size()), out.constData());
        return false;
    }
    const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
    if (err_obj.value("code"_L1).toString() != "network-failure"_L1 ||
        err_obj.value("exitCode"_L1).toInt() != 4)
    {
        std::fprintf(stderr,
                     "FAIL [jsonSilentFailureFallback]: wrong error JSON: %s\n",
                     out.constData());
        return false;
    }
    std::fprintf(stderr, "PASS [jsonSilentFailureFallback]\n");
    return true;
}

bool test_forwardGetsReadOnlySubsystemsAndValidatesIds()
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !populateSampleDataDir(tmp.path()))
    {
        return false;
    }
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    const QList<DirEntrySnapshot> before = snapshotDirectory(tmp.path());

    PeerServerThread server(app_id);
    server.start();
    if (!server.waitUntilReady())
    {
        std::fprintf(stderr,
                     "FAIL [forwardGetsReadOnlySubsystems]: peer server failed\n");
        server.quit();
        server.wait();
        return false;
    }

    // 1) Unknown ID: should exit 3, send no message, and not touch data dir.
    bool had_subsystems_missing = false;
    {
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(
            std::make_unique<ForwardingTestCommand>(&had_subsystems_missing));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"fwd"_s,
             u"nonexistent"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(out);
        if (!had_subsystems_missing ||
            rc != Cli::toInt(Cli::ExitCode::NotFound) ||
            doc.object()
                    .value("error"_L1)
                    .toObject()
                    .value("code"_L1)
                    .toString() != "not-found"_L1)
        {
            std::fprintf(
                stderr,
                "FAIL [forwardGetsReadOnlySubsystems/missing]: had_sub=%d "
                "rc=%d out=%s\n",
                had_subsystems_missing ? 1 : 0, rc, out.constData());
            server.quit();
            server.wait();
            return false;
        }
    }

    // 2) Known ID ("demo"): should forward message and exit 0.
    bool had_subsystems_demo = false;
    {
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(std::make_unique<ForwardingTestCommand>(&had_subsystems_demo));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"fwd"_s,
             u"demo"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(out);
        if (!had_subsystems_demo || rc != 0 ||
            !doc.object().value("forwarded"_L1).toBool())
        {
            std::fprintf(
                stderr,
                "FAIL [forwardGetsReadOnlySubsystems/demo]: had_sub=%d rc=%d "
                "out=%s\n",
                had_subsystems_demo ? 1 : 0, rc, out.constData());
            server.quit();
            server.wait();
            return false;
        }
    }

    server.quit();
    server.wait();

    const QList<QByteArray> msgs = server.receivedMessages();
    if (msgs.size() != 1 || !msgs.at(0).contains("\"demo\""))
    {
        std::fprintf(stderr,
                     "FAIL [forwardGetsReadOnlySubsystems]: expected 1 message "
                     "for demo, got %zu\n",
                     static_cast<size_t>(msgs.size()));
        return false;
    }

    const QList<DirEntrySnapshot> after = snapshotDirectory(tmp.path());
    if (before != after)
    {
        std::fprintf(stderr,
                     "FAIL [forwardGetsReadOnlySubsystems]: data dir was "
                     "modified during read-only forwarding\n");
        return false;
    }

    std::fprintf(stderr, "PASS [forwardGetsReadOnlySubsystemsAndValidatesIds]\n");
    return true;
}

bool test_guiQueuesMessagesDuringSetupWizard()
{
    // Place the temp folder outside QDir::tempPath() so MainWindow does not
    // open the modal "instance folder is in a temporary folder" QMessageBox.
    QTemporaryDir tmp(QDir::currentPath() + u"/cliapp-wizard-XXXXXX"_s);
    if (!tmp.isValid())
    {
        return false;
    }
    // Leave Language empty so SetupWizard opens, but skip the interactive
    // Curseforge API key QMessageBox when startup finishes.
    if (!writeFileWithPastMtime(
            tmp.path() + u"/polymc.cfg"_s,
            QByteArray("[General]\nFlameKeyShouldBeFetchedOnStartup=false\n")))
    {
        return false;
    }
    const QString saved_cwd = QDir::currentPath();
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    ApplicationMessage launch_msg;
    launch_msg.command = u"launch"_s;
    launch_msg.args.insert(u"id"_s, u"queued-during-wizard-id"_s);

    bool sent = false;
    {
        ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
        Application app(argv.m_argc, argv.m_ptrs.data());
        if (app.status() != Application::StartingUp)
        {
            std::fprintf(stderr,
                         "FAIL [guiQueuesMessagesDuringSetupWizard]: expected "
                         "StartingUp (setup wizard), got %d\n",
                         static_cast<int>(app.status()));
            QDir::setCurrent(saved_cwd);
            return false;
        }
        QMetaObject::invokeMethod(&app, &Application::start,
                                  Qt::QueuedConnection);
        WizardDriver driver(&app, app_id, launch_msg.serialize());
        driver.start();
        app.exec();
        sent = driver.messageSent();
    }
    QDir::setCurrent(saved_cwd);

    if (!sent)
    {
        std::fprintf(stderr,
                     "FAIL [guiQueuesMessagesDuringSetupWizard]: message not "
                     "sent\n");
        return false;
    }

    QFile log_file(tmp.path() + u"/PolyMC-0.log"_s);
    if (!log_file.open(QIODevice::ReadOnly))
    {
        std::fprintf(stderr,
                     "FAIL [guiQueuesMessagesDuringSetupWizard]: no log file\n");
        return false;
    }
    const QByteArray log = log_file.readAll();
    if (!log.contains("queued-during-wizard-id") ||
        !log.contains("resolves to nothing"))
    {
        std::fprintf(stderr,
                     "FAIL [guiQueuesMessagesDuringSetupWizard]: queued launch "
                     "message was dropped instead of processed after wizard\n");
        return false;
    }
    std::fprintf(stderr, "PASS [guiQueuesMessagesDuringSetupWizard]\n");
    return true;
}

class SilentAckPeerHandler : public QObject
{
    Q_OBJECT

public:
    SilentAckPeerHandler(QLocalServer* server, QMutex& mutex,
                         QList<QByteArray>& received,
                         QObject* parent = nullptr)
        : QObject(parent),
          m_server(server),
          m_mutex(mutex),
          m_received(received)
    {
        connect(m_server, &QLocalServer::newConnection, this,
                &SilentAckPeerHandler::onNewConnection);
    }

    void drainPending()
    {
        onNewConnection();
        for (auto it = m_buffers.begin(); it != m_buffers.end(); ++it)
        {
            if (it.key()->bytesAvailable() > 0)
            {
                consumeSocket(it.key());
            }
        }
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QLocalSocket* sock = m_server->nextPendingConnection())
        {
            m_buffers.insert(sock, QByteArray());
            connect(sock, &QLocalSocket::readyRead, this,
                    &SilentAckPeerHandler::onReadyRead);
            connect(sock, &QLocalSocket::disconnected, this,
                    &SilentAckPeerHandler::onDisconnected);
            if (sock->bytesAvailable() > 0)
            {
                consumeSocket(sock);
            }
            if (sock->state() == QLocalSocket::UnconnectedState)
            {
                cleanupSocket(sock);
            }
        }
    }

    void onReadyRead()
    {
        auto* sock = qobject_cast<QLocalSocket*>(sender());
        if (sock)
        {
            consumeSocket(sock);
        }
    }

    void onDisconnected()
    {
        auto* sock = qobject_cast<QLocalSocket*>(sender());
        if (!sock)
        {
            return;
        }
        if (sock->bytesAvailable() > 0)
        {
            consumeSocket(sock);
        }
        cleanupSocket(sock);
    }

private:
    void consumeSocket(QLocalSocket* sock)
    {
        const QByteArray chunk = sock->readAll();
        auto it = m_buffers.find(sock);
        if (it == m_buffers.end())
        {
            return;
        }
        QByteArray& buf = it.value();
        buf.append(chunk);

        constexpr quint32 k_max_message_bytes = 16 * 1024 * 1024;
        constexpr qsizetype k_header_len =
            static_cast<qsizetype>(sizeof(quint32));
        while (buf.size() >= k_header_len)
        {
            quint32 payload_len = 0;
            {
                QDataStream ds(buf);
                ds >> payload_len;
                if (ds.status() != QDataStream::Ok ||
                    payload_len > k_max_message_bytes)
                {
                    buf.clear();
                    break;
                }
            }
            const qsizetype body_len = static_cast<qsizetype>(payload_len);
            const qsizetype total_len = k_header_len + body_len;
            if (buf.size() < total_len)
            {
                break;
            }
            const QByteArray payload = buf.mid(k_header_len, body_len);
            buf.remove(0, total_len);
            // Intentionally never write "ack" and leave the socket open so the
            // client's write completes (even on zero-buffer Windows named
            // pipes) while its ACK wait times out.
            {
                QMutexLocker locker(&m_mutex);
                m_received.append(payload);
            }
        }
    }

    void cleanupSocket(QLocalSocket* sock)
    {
        if (!m_buffers.remove(sock))
        {
            return;
        }
        sock->disconnect(this);
        sock->deleteLater();
    }

    QLocalServer* m_server = nullptr;
    QMutex& m_mutex;
    QList<QByteArray>& m_received;
    QHash<QLocalSocket*, QByteArray> m_buffers;
};

class PausedPeerServerThread : public QThread
{
public:
    explicit PausedPeerServerThread(const ApplicationId& app_id)
        : m_app_id(app_id)
    {
    }

    bool waitUntilListening()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_listening;
    }

    void stop()
    {
        quit();
        wait();
    }

    QList<QByteArray> drainMessagesAndStop()
    {
        quit();
        wait();
        QMutexLocker locker(&m_mutex);
        return m_received;
    }

protected:
    void run() override
    {
        // Declare peer before server so server closes before peer unlocks.
        LocalPeer peer(nullptr, m_app_id);
        QLocalServer server;
        SilentAckPeerHandler handler(&server, m_mutex, m_received);

        bool listening = false;
        if (peer.tryAcquireLock())
        {
            const QString sock_name = m_app_id.toString();
            listening = server.listen(sock_name);
            if (!listening &&
                server.serverError() == QAbstractSocket::AddressInUseError)
            {
                QLocalServer::removeServer(sock_name);
                listening = server.listen(sock_name);
            }
        }

        {
            QMutexLocker locker(&m_mutex);
            m_listening = listening;
            m_ready = true;
            m_cond.wakeAll();
        }

        if (listening)
        {
            exec();
            handler.drainPending();
        }
    }

private:
    ApplicationId m_app_id;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_listening = false;
    QList<QByteArray> m_received;
};

class DyingPeerServerThread : public QThread
{
public:
    DyingPeerServerThread(const ApplicationId& app_id, int close_after_ms)
        : m_app_id(app_id), m_close_after_ms(close_after_ms)
    {
    }

    bool waitUntilListening()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_listening;
    }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        const bool listening = !peer.isClient();
        {
            QMutexLocker locker(&m_mutex);
            m_listening = listening;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (listening)
        {
            QThread::msleep(static_cast<unsigned long>(m_close_after_ms));
        }
    }

private:
    ApplicationId m_app_id;
    int m_close_after_ms = 0;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_listening = false;
};

class QuittingPeerServerThread : public QThread
{
public:
    QuittingPeerServerThread(const ApplicationId& app_id, int teardown_ms)
        : m_app_id(app_id), m_teardown_ms(teardown_ms)
    {
    }

    bool waitUntilShuttingDown()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_shutting_down)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_listening;
    }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        const bool listening = !peer.isClient();
        if (listening)
        {
            // Run the event loop briefly as a normal GUI copy, then exit the
            // loop and hold LocalPeer open during simulated ~Application()
            // teardown before ~LocalPeer() closes the socket and unlocks.
            QEventLoop loop;
            QTimer::singleShot(20, &loop, &QEventLoop::quit);
            loop.exec();
        }
        {
            QMutexLocker locker(&m_mutex);
            m_listening = listening;
            m_shutting_down = true;
            m_cond.wakeAll();
        }
        if (listening)
        {
            QThread::msleep(static_cast<unsigned long>(m_teardown_ms));
        }
    }

private:
    ApplicationId m_app_id;
    int m_teardown_ms = 0;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_shutting_down = false;
    bool m_listening = false;
};

class BriefLockHolderThread : public QThread
{
public:
    BriefLockHolderThread(const ApplicationId& app_id, int hold_ms)
        : m_app_id(app_id), m_hold_ms(hold_ms)
    {
    }

    bool waitUntilLocked()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_locked;
    }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        const bool locked = peer.tryAcquireLock();
        {
            QMutexLocker locker(&m_mutex);
            m_locked = locked;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (locked)
        {
            QThread::msleep(static_cast<unsigned long>(m_hold_ms));
        }
    }

private:
    ApplicationId m_app_id;
    int m_hold_ms = 0;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_locked = false;
};

class HoldLockUntilStoppedThread : public QThread
{
public:
    explicit HoldLockUntilStoppedThread(const ApplicationId& app_id)
        : m_app_id(app_id)
    {
    }

    bool waitUntilLocked()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_locked;
    }

    void stop()
    {
        {
            QMutexLocker locker(&m_mutex);
            m_stop = true;
            m_cond.wakeAll();
        }
        wait();
    }

protected:
    void run() override
    {
        LocalPeer peer(nullptr, m_app_id);
        const bool locked = peer.tryAcquireLock();
        QMutexLocker locker(&m_mutex);
        m_locked = locked;
        m_ready = true;
        m_cond.wakeAll();
        while (!m_stop)
        {
            m_cond.wait(&m_mutex, 100);
        }
    }

private:
    ApplicationId m_app_id;
    QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_locked = false;
    bool m_stop = false;
};

bool test_jsonHelpAndVersion()
{
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"--json"_s, u"--version"_s},
                              nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        if (rc != 0 || err.error != QJsonParseError::NoError ||
            doc.object().value("version"_L1).toString().isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [jsonHelpAndVersion/version]: rc=%d out=%s\n",
                         rc, out.constData());
            return false;
        }
    }
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"--json"_s, u"--help"_s}, nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        if (rc != 0 || err.error != QJsonParseError::NoError ||
            !doc.object().value("help"_L1).toString().contains("Options:"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [jsonHelpAndVersion/help]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }
    {
        StdoutCapture capture;
        const int rc =
            runApp({u"polymc"_s, u"--json"_s, u"--help-all"_s}, nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        if (rc != 0 || err.error != QJsonParseError::NoError ||
            !doc.object().value("help"_L1).toString().contains(
                "Qt options:"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [jsonHelpAndVersion/help-all]: rc=%d out=%s\n",
                         rc, out.constData());
            return false;
        }
    }
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"info"_s, u"--json"_s, u"--help"_s}, nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        if (rc != 0 || err.error != QJsonParseError::NoError ||
            !doc.object().value("help"_L1).toString().contains(
                "Usage: polymc [global options] info"_L1))
        {
            std::fprintf(stderr,
                         "FAIL [jsonHelpAndVersion/info-help]: rc=%d out=%s\n",
                         rc, out.constData());
            return false;
        }
    }
    std::fprintf(stderr, "PASS [jsonHelpAndVersion]\n");
    return true;
}

bool test_doubleStartSlowPeerAndBriefLockRetry()
{
    bool ok = true;

    // 1) Slow/unresponsive listening GUI socket should end quietly (exit 0),
    // not show a false AlreadyRunning error (exit 7).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        PausedPeerServerThread slow_peer(app_id);
        slow_peer.start();
        if (!slow_peer.waitUntilListening())
        {
            slow_peer.stop();
            return false;
        }

        const int rc = runApp({u"polymc"_s, u"-d"_s, tmp.path()}, nullptr);
        slow_peer.stop();

        if (rc != 0)
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartSlowPeer]: expected exit 0, got "
                         "%d\n",
                         rc);
            return false;
        }
    }

    // 1b) Slow/unresponsive listening GUI socket with --import must still send
    // both "activate" and "import" (Finding 1).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        PausedPeerServerThread slow_peer(app_id);
        slow_peer.start();
        if (!slow_peer.waitUntilListening())
        {
            slow_peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s,
             u"/tmp/fake-pack.zip"_s},
            nullptr);
        const QList<QByteArray> msgs = slow_peer.drainMessagesAndStop();

        bool saw_activate = false;
        bool saw_import = false;
        for (const QByteArray& raw : msgs)
        {
            if (raw.contains("activate"))
            {
                saw_activate = true;
            }
            if (raw.contains("import") && raw.contains("fake-pack.zip"))
            {
                saw_import = true;
            }
        }
        if (rc != 0 || !saw_activate || !saw_import)
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartSlowPeerImport]: rc=%d msgs=%zu "
                         "activate=%d import=%d\n",
                         rc, static_cast<size_t>(msgs.size()),
                         saw_activate ? 1 : 0, saw_import ? 1 : 0);
            ok = false;
        }
    }

    // 1c) First copy disappears while second start is waiting for ACK ->
    // second start acquires the lock and continues normal startup (Finding 2).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        DyingPeerServerThread dying_peer(app_id, 250);
        dying_peer.start();
        if (!dying_peer.waitUntilListening())
        {
            dying_peer.wait();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--launch"_s,
             u"nonexistent"_s},
            nullptr);
        dying_peer.wait();

        if (rc != Cli::toInt(Cli::ExitCode::NotFound))
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartPeerDisappears]: expected exit 3 "
                         "(normal startup after peer closed), got %d\n",
                         rc);
            ok = false;
        }
    }

    // 1d) First copy quits normally (event loop exited, socket stays open
    // briefly during ~Application() teardown before ~LocalPeer() closes it) ->
    // second start acquires the lock and continues normal startup (Finding 2).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        int fake_argc = 1;
        char fake_arg0[] = "quit-prep";
        char* fake_argv[] = {fake_arg0, nullptr};
        QuittingPeerServerThread quitting_peer(app_id, 250);
        {
            QCoreApplication prep_app(fake_argc, fake_argv);
            quitting_peer.start();
            if (!quitting_peer.waitUntilShuttingDown())
            {
                quitting_peer.wait();
                return false;
            }
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--launch"_s,
             u"nonexistent"_s},
            nullptr);
        quitting_peer.wait();

        if (rc != Cli::toInt(Cli::ExitCode::NotFound))
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartPeerQuitsNormally]: expected exit 3 "
                         "(normal startup after clean quit), got %d\n",
                         rc);
            ok = false;
        }
    }

    // 2) Brief lock-only holder exits during GUI startup (longer than one
    // send attempt, exercising the retry loop) -> GUI acquires the lock and
    // proceeds with normal startup (--launch nonexistent exits 3 instead of
    // AlreadyRunning exit 7).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        BriefLockHolderThread brief_lock(app_id, 400);
        brief_lock.start();
        if (!brief_lock.waitUntilLocked())
        {
            brief_lock.wait();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--launch"_s,
             u"nonexistent"_s},
            nullptr);
        brief_lock.wait();

        if (rc != Cli::toInt(Cli::ExitCode::NotFound))
        {
            std::fprintf(stderr,
                         "FAIL [briefLockRetry]: expected exit 3 (normal start "
                         "after lock release), got %d\n",
                         rc);
            return false;
        }
    }

    // 3) Persistent lock-only holder (no listening socket) -> GUI exits 7.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        HoldLockUntilStoppedThread long_lock(app_id);
        long_lock.start();
        if (!long_lock.waitUntilLocked())
        {
            long_lock.stop();
            return false;
        }

        const int rc = runApp({u"polymc"_s, u"-d"_s, tmp.path()}, nullptr);
        long_lock.stop();

        if (rc != Cli::toInt(Cli::ExitCode::AlreadyRunning))
        {
            std::fprintf(stderr,
                         "FAIL [persistentLockOnly]: expected exit 7, got %d\n",
                         rc);
            return false;
        }
    }

    if (!ok)
    {
        return false;
    }
    std::fprintf(stderr, "PASS [doubleStartSlowPeerAndBriefLockRetry]\n");
    return true;
}

bool test_infoCanonicalPathMatchesRunningPeer()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString real_dir = QDir(tmp.path()).filePath(u"real-data"_s);
    if (!QDir().mkpath(real_dir))
    {
        return false;
    }
#ifdef Q_OS_WIN
    if (!QDir().mkpath(QDir(tmp.path()).filePath(u"sub"_s)))
    {
        return false;
    }
    const QString alias_dir = QDir(tmp.path()).filePath(u"sub/../real-data"_s);
#else
    const QString alias_dir = QDir(tmp.path()).filePath(u"link-data"_s);
    if (!QFile::link(real_dir, alias_dir))
    {
        return false;
    }
#endif

    const QString canonical = QFileInfo(real_dir).canonicalFilePath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);
    HoldLockUntilStoppedThread peer_holder(app_id);
    peer_holder.start();
    if (!peer_holder.waitUntilLocked())
    {
        peer_holder.stop();
        return false;
    }

    StdoutCapture capture;
    const int rc = runApp(
        {u"polymc"_s, u"-d"_s, alias_dir, u"--json"_s, u"info"_s}, nullptr);
    const QByteArray out = capture.readAll();
    peer_holder.stop();

    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
    if (rc != 0 || err.error != QJsonParseError::NoError ||
        !doc.object().value("running"_L1).toBool() ||
        doc.object().value("dataDir"_L1).toString() != canonical)
    {
        std::fprintf(stderr,
                     "FAIL [infoCanonicalPathMatchesRunningPeer]: rc=%d "
                     "expected=%s out=%s\n",
                     rc, qPrintable(canonical), out.constData());
        return false;
    }
    std::fprintf(stderr, "PASS [infoCanonicalPathMatchesRunningPeer]\n");
    return true;
}

bool test_forwardToSlowPeerVsLockOnly()
{
    bool ok = true;
    QTemporaryDir tmp;
    if (!tmp.isValid() || !populateSampleDataDir(tmp.path()))
    {
        return false;
    }
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    // 1) Listening peer does not ACK in time -> exit 1 (GeneralFailure), NOT 7
    {
        PausedPeerServerThread slow_peer(app_id);
        slow_peer.start();
        if (!slow_peer.waitUntilListening())
        {
            slow_peer.stop();
            return false;
        }

        bool had_subsystems = false;
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(std::make_unique<ForwardingTestCommand>(&had_subsystems));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"fwd"_s,
             u"demo"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        const QList<QByteArray> msgs = slow_peer.drainMessagesAndStop();

        const QJsonDocument doc = QJsonDocument::fromJson(out);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
            err_obj.value("code"_L1).toString() != "general-failure"_L1 ||
            err_obj.value("exitCode"_L1).toInt() != 1 || msgs.isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [forwardToSlowPeer]: rc=%d msgs=%zu out=%s\n",
                         rc, static_cast<size_t>(msgs.size()),
                         out.constData());
            ok = false;
        }
    }

    // 2) Peer closes connection without answering -> exit 1 (GeneralFailure), NOT 7
    {
        DyingPeerServerThread dying_peer(app_id, 250);
        dying_peer.start();
        if (!dying_peer.waitUntilListening())
        {
            dying_peer.wait();
            return false;
        }

        bool had_subsystems = false;
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(std::make_unique<ForwardingTestCommand>(&had_subsystems));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"fwd"_s,
             u"demo"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        dying_peer.wait();

        const QJsonDocument doc = QJsonDocument::fromJson(out);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
            err_obj.value("code"_L1).toString() != "general-failure"_L1 ||
            err_obj.value("exitCode"_L1).toInt() != 1)
        {
            std::fprintf(stderr, "FAIL [forwardToDyingPeer]: rc=%d out=%s\n", rc,
                         out.constData());
            ok = false;
        }
    }

    // 3) Lock-only holder (no listening socket) -> exit 7 (AlreadyRunning)
    {
        HoldLockUntilStoppedThread lock_only(app_id);
        lock_only.start();
        if (!lock_only.waitUntilLocked())
        {
            lock_only.stop();
            return false;
        }

        bool had_subsystems = false;
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(std::make_unique<ForwardingTestCommand>(&had_subsystems));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"fwd"_s,
             u"demo"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        lock_only.stop();

        const QJsonDocument doc = QJsonDocument::fromJson(out);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::AlreadyRunning) ||
            err_obj.value("code"_L1).toString() != "already-running"_L1 ||
            err_obj.value("exitCode"_L1).toInt() != 7)
        {
            std::fprintf(stderr, "FAIL [forwardToLockOnly]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    if (!ok)
    {
        return false;
    }
    std::fprintf(stderr, "PASS [forwardToSlowPeerVsLockOnly]\n");
    return true;
}

class ImportDropPeerThread : public QThread
{
public:
    ImportDropPeerThread(const ApplicationId& app_id, bool timeout_first,
                         int drop_import_count)
        : m_app_id(app_id),
          m_timeout_first(timeout_first),
          m_drop_import_count(drop_import_count)
    {
    }

    bool waitUntilListening()
    {
        QMutexLocker locker(&m_mutex);
        while (!m_ready)
        {
            if (!m_cond.wait(&m_mutex, 5000))
            {
                return false;
            }
        }
        return m_listening;
    }

    void stop()
    {
        {
            QMutexLocker locker(&m_mutex);
            m_stop = true;
        }
        wait();
    }

    QList<QByteArray> receivedMessages() const
    {
        QMutexLocker locker(&m_mutex);
        return m_received;
    }

    QList<QByteArray> ackedMessages() const
    {
        QMutexLocker locker(&m_mutex);
        return m_acked;
    }

protected:
    void run() override
    {
        LocalPeer lock_holder(nullptr, m_app_id);
        const bool locked = lock_holder.tryAcquireLock();
        QLocalServer server;
        bool listening = false;
        if (locked)
        {
            const QString sock_name = m_app_id.toString();
            QLocalServer::removeServer(sock_name);
            listening = server.listen(sock_name);
        }
        {
            QMutexLocker locker(&m_mutex);
            m_listening = listening;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (!listening)
        {
            return;
        }

        int conn_index = 0;
        int dropped_imports = 0;
        std::vector<std::unique_ptr<QLocalSocket>> held_open;
        while (true)
        {
            {
                QMutexLocker locker(&m_mutex);
                if (m_stop)
                {
                    break;
                }
            }
            if (!server.waitForNewConnection(50))
            {
                continue;
            }
            while (QLocalSocket* raw_sock = server.nextPendingConnection())
            {
                std::unique_ptr<QLocalSocket> sock(raw_sock);
                const int idx = conn_index++;

                QByteArray payload;
                if (sock->bytesAvailable() >=
                        static_cast<qint64>(sizeof(quint32)) ||
                    sock->waitForReadyRead(1000))
                {
                    QDataStream ds(sock.get());
                    quint32 expected = 0;
                    ds >> expected;
                    while (payload.size() < static_cast<qsizetype>(expected))
                    {
                        if (sock->bytesAvailable() == 0 &&
                            !sock->waitForReadyRead(1000))
                        {
                            break;
                        }
                        payload.append(sock->read(
                            static_cast<qint64>(expected) - payload.size()));
                    }
                }

                {
                    QMutexLocker locker(&m_mutex);
                    m_received.append(payload);
                }

                if (idx == 0 && m_timeout_first)
                {
                    held_open.push_back(std::move(sock));
                    continue;
                }

                if (idx > 0 && dropped_imports < m_drop_import_count)
                {
                    ++dropped_imports;
                    sock->abort();
                    continue;
                }

                sock->write("ack", 3);
                sock->flush();
                sock->waitForBytesWritten(1000);
                sock->disconnectFromServer();
                {
                    QMutexLocker locker(&m_mutex);
                    m_acked.append(payload);
                }
            }
        }
    }

private:
    ApplicationId m_app_id;
    bool m_timeout_first = false;
    int m_drop_import_count = 0;
    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    bool m_listening = false;
    bool m_stop = false;
    QList<QByteArray> m_received;
    QList<QByteArray> m_acked;
};

bool test_importRetryWhenPeerClosesDuringImport()
{
    bool ok = true;

    // 1) Peer ACKs "activate", closes first "import" without ACK while lock
    // remains held, then ACKs retried "import". Must NOT re-send "activate"
    // and must deliver "import" on retry.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, false, 1);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s,
             u"/tmp/retry-pack.zip"_s},
            nullptr);
        peer.stop();

        const QList<QByteArray> received = peer.receivedMessages();
        const QList<QByteArray> acked = peer.ackedMessages();
        int activate_sent = 0;
        int import_acked = 0;
        for (const QByteArray& raw : received)
        {
            if (raw.contains("activate"))
            {
                ++activate_sent;
            }
        }
        for (const QByteArray& raw : acked)
        {
            if (raw.contains("import") && raw.contains("retry-pack.zip"))
            {
                ++import_acked;
            }
        }
        if (rc != 0 || activate_sent != 1 || import_acked != 1)
        {
            std::fprintf(stderr,
                         "FAIL [importRetryOnPeerClosed]: rc=%d "
                         "activate_sent=%d import_acked=%d received=%zu\n",
                         rc, activate_sent, import_acked,
                         static_cast<size_t>(received.size()));
            ok = false;
        }
    }

    // 2) Peer times out on "activate", closes first "import" without ACK, then
    // ACKs retried "import". "activate" must NEVER be sent a second time.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, true, 1);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s,
             u"/tmp/timeout-then-retry.zip"_s},
            nullptr);
        peer.stop();

        const QList<QByteArray> received = peer.receivedMessages();
        const QList<QByteArray> acked = peer.ackedMessages();
        int activate_sent = 0;
        int import_acked = 0;
        for (const QByteArray& raw : received)
        {
            if (raw.contains("activate"))
            {
                ++activate_sent;
            }
        }
        for (const QByteArray& raw : acked)
        {
            if (raw.contains("import") &&
                raw.contains("timeout-then-retry.zip"))
            {
                ++import_acked;
            }
        }
        if (rc != 0 || activate_sent != 1 || import_acked != 1)
        {
            std::fprintf(stderr,
                         "FAIL [importRetryAfterActivateTimeout]: rc=%d "
                         "activate_sent=%d import_acked=%d received=%zu\n",
                         rc, activate_sent, import_acked,
                         static_cast<size_t>(received.size()));
            ok = false;
        }
    }

    // 3) Peer ACKs "activate" then closes EVERY "import" attempt while lock
    // remains held -> must fail with exit 7 (AlreadyRunning), NOT exit 0.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, false, 10);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s,
             u"/tmp/always-dropped.zip"_s},
            nullptr);
        peer.stop();

        const QList<QByteArray> received = peer.receivedMessages();
        int activate_sent = 0;
        for (const QByteArray& raw : received)
        {
            if (raw.contains("activate"))
            {
                ++activate_sent;
            }
        }
        if (rc != Cli::toInt(Cli::ExitCode::AlreadyRunning) ||
            activate_sent != 1)
        {
            std::fprintf(stderr,
                         "FAIL [importAlwaysDroppedExits7]: rc=%d "
                         "activate_sent=%d received=%zu\n",
                         rc, activate_sent,
                         static_cast<size_t>(received.size()));
            ok = false;
        }
    }

    if (!ok)
    {
        return false;
    }
    std::fprintf(stderr, "PASS [importRetryWhenPeerClosesDuringImport]\n");
    return true;
}

class DeferredSucceedTask : public Task
{
    Q_OBJECT

public:
    explicit DeferredSucceedTask(QObject* parent = nullptr) : Task(parent) {}

protected:
    void executeTask() override
    {
        QTimer::singleShot(0, this, &DeferredSucceedTask::complete);
    }

private Q_SLOTS:
    void complete() { emitSucceeded(); }
};

class TaskFinishCommand : public Cli::Command
{
    Q_OBJECT

public:
    struct ProbeState
    {
        bool m_destroyed = false;
        bool m_alive_after_first_finish = false;
        bool m_alive_after_second_finish = false;
        bool m_task_finished_seen = false;
    };

    explicit TaskFinishCommand(ProbeState* state, QObject* parent = nullptr)
        : Command(parent), m_state(state)
    {
    }

    ~TaskFinishCommand() override
    {
        if (m_state)
        {
            m_state->m_destroyed = true;
        }
    }

    QString group() const override { return u"taskfinish"_s; }
    QString summary() const override
    {
        return u"Finish from owned Task::succeeded"_s;
    }
    bool changesData() const noexcept override { return false; }
    bool needsLauncherSubsystems() const noexcept override { return false; }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        auto* task = new DeferredSucceedTask(this);
        connect(task, &Task::succeeded, this,
                &TaskFinishCommand::onTaskSucceeded);
        connect(task, &Task::finished, this,
                &TaskFinishCommand::onTaskFinished);
        task->start();
    }

private Q_SLOTS:
    void onTaskSucceeded()
    {
        ProbeState* const state = m_state;
        finish(Cli::ExitCode::NotFound);
        if (state)
        {
            state->m_alive_after_first_finish = !state->m_destroyed;
        }
        finish(Cli::ExitCode::GeneralFailure);
        if (state)
        {
            state->m_alive_after_second_finish = !state->m_destroyed;
        }
    }

    void onTaskFinished()
    {
        if (m_state)
        {
            m_state->m_task_finished_seen = !m_state->m_destroyed;
        }
    }

private:
    ProbeState* m_state = nullptr;
};

bool test_taskFinishDoesNotDestroyCommandSynchronously()
{
    TaskFinishCommand::ProbeState state;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<TaskFinishCommand>(&state));

    const int rc = runApp({u"polymc"_s, u"taskfinish"_s}, std::move(reg));

    if (rc != Cli::toInt(Cli::ExitCode::NotFound) ||
        !state.m_alive_after_first_finish ||
        !state.m_alive_after_second_finish || !state.m_task_finished_seen ||
        !state.m_destroyed)
    {
        std::fprintf(stderr,
                     "FAIL [taskFinishDoesNotDestroyCommandSynchronously]: "
                     "rc=%d alive1=%d alive2=%d task_finished=%d destroyed=%d\n",
                     rc, state.m_alive_after_first_finish ? 1 : 0,
                     state.m_alive_after_second_finish ? 1 : 0,
                     state.m_task_finished_seen ? 1 : 0,
                     state.m_destroyed ? 1 : 0);
        return false;
    }
    std::fprintf(stderr,
                 "PASS [taskFinishDoesNotDestroyCommandSynchronously]\n");
    return true;
}

class DryRunMutateCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit DryRunMutateCommand(bool* ran, QObject* parent = nullptr)
        : Command(parent), m_ran(ran)
    {
    }

    QString group() const override { return u"dryrun"_s; }
    QString summary() const override { return u"Test dynamic changesData"_s; }
    QList<Cli::OptionSpec> options() const override
    {
        return {{u"dry-run"_s, QChar(), QString(), u"Preview only"_s, false}};
    }
    bool changesData() const noexcept override { return true; }
    bool changesData(const Cli::ParsedCommandArgs& args) const noexcept override
    {
        return !args.hasOption(u"dry-run"_s);
    }
    bool needsLauncherSubsystems() const noexcept override { return false; }

    void start(const Cli::Context& context) override
    {
        if (m_ran)
        {
            *m_ran = true;
        }
        if (context.m_output && context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"dryRun"_s, context.m_args.hasOption(u"dry-run"_s));
            context.m_output->writeJson(obj);
        }
        finish(Cli::ExitCode::Success);
    }

private:
    bool* m_ran = nullptr;
};

bool test_qtPlatformFlagNotHijackedInCliMode()
{
    // 1) Invalid --platform in CLI mode must return UsageError (2) + JSON,
    //    never abort via QApplication's qFatal().
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"--json"_s, u"info"_s,
                               u"--platform"_s, u"bogus"_s},
                              nullptr);
        const QByteArray out = capture.readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(out);
        if (rc != Cli::toInt(Cli::ExitCode::UsageError) || !doc.isObject() ||
            doc.object()
                    .value("error"_L1)
                    .toObject()
                    .value("code"_L1)
                    .toString() != "usage-error"_L1)
        {
            std::fprintf(stderr,
                         "FAIL [qtPlatformFlagNotHijacked/bogus]: rc=%d out=%s\n",
                         rc, out.constData());
            return false;
        }
    }

    // 2) -platform after `--` must reach the CLI parser instead of being
    //    stripped by QApplication.
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"--json"_s, u"info"_s, u"--"_s,
                               u"-platform"_s},
                              nullptr);
        const QByteArray out = capture.readAll();
        const QJsonDocument doc = QJsonDocument::fromJson(out);
        if (rc != Cli::toInt(Cli::ExitCode::UsageError) || !doc.isObject())
        {
            std::fprintf(
                stderr,
                "FAIL [qtPlatformFlagNotHijacked/double-dash]: rc=%d out=%s\n",
                rc, out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [qtPlatformFlagNotHijackedInCliMode]\n");
    return true;
}

bool test_dynamicChangesDataDryRunAllowsConcurrentPeer()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString missing_dir = tmp.path() + u"/nonexistent-data"_s;
    const ApplicationId app_id = ApplicationId::fromPath(tmp.path());

    PeerServerThread server(app_id);
    server.start();
    if (!server.waitUntilReady())
    {
        server.quit();
        server.wait();
        return false;
    }

    bool ran = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<DryRunMutateCommand>(&ran));
    StdoutCapture capture;
    const int rc = runApp({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                           u"dryrun"_s, u"--dry-run"_s},
                          std::move(reg));
    const QByteArray out = capture.readAll();

    server.quit();
    server.wait();

    if (rc != 0 || !ran)
    {
        std::fprintf(stderr,
                     "FAIL [dynamicChangesDataDryRun/peer]: rc=%d ran=%d out=%s\n",
                     rc, ran ? 1 : 0, out.constData());
        return false;
    }

    // Dry-run against a nonexistent dir must not create the data folder.
    bool ran_missing = false;
    auto reg2 = std::make_unique<Cli::Registry>();
    reg2->add(std::make_unique<DryRunMutateCommand>(&ran_missing));
    const int rc2 = runApp({u"polymc"_s, u"-d"_s, missing_dir, u"--json"_s,
                            u"dryrun"_s, u"--dry-run"_s},
                           std::move(reg2));
    if (rc2 != 0 || !ran_missing || QFileInfo::exists(missing_dir))
    {
        std::fprintf(stderr,
                     "FAIL [dynamicChangesDataDryRun/missing]: rc=%d ran=%d "
                     "exists=%d\n",
                     rc2, ran_missing ? 1 : 0,
                     QFileInfo::exists(missing_dir) ? 1 : 0);
        return false;
    }

    std::fprintf(stderr,
                 "PASS [dynamicChangesDataDryRunAllowsConcurrentPeer]\n");
    return true;
}

}  // namespace

int main(int /*argc*/, char* /*argv*/[])
{
    qputenv("QT_QPA_PLATFORM", "offscreen");

    int failures = 0;
    if (!test_readOnlyDataFolderUntouched())
    {
        ++failures;
    }
    if (!test_readOnlyMissingDataDirExits3())
    {
        ++failures;
    }
    if (!test_jsonSilentFailureFallback())
    {
        ++failures;
    }
    if (!test_forwardGetsReadOnlySubsystemsAndValidatesIds())
    {
        ++failures;
    }
    if (!test_guiQueuesMessagesDuringSetupWizard())
    {
        ++failures;
    }
    if (!test_jsonHelpAndVersion())
    {
        ++failures;
    }
    if (!test_doubleStartSlowPeerAndBriefLockRetry())
    {
        ++failures;
    }
    if (!test_infoCanonicalPathMatchesRunningPeer())
    {
        ++failures;
    }
    if (!test_forwardToSlowPeerVsLockOnly())
    {
        ++failures;
    }
    if (!test_importRetryWhenPeerClosesDuringImport())
    {
        ++failures;
    }
    if (!test_taskFinishDoesNotDestroyCommandSynchronously())
    {
        ++failures;
    }
    if (!test_qtPlatformFlagNotHijackedInCliMode())
    {
        ++failures;
    }
    if (!test_dynamicChangesDataDryRunAllowsConcurrentPeer())
    {
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

#include "CliApp_test.moc"
