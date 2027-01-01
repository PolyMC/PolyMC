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
#include "ui/InstanceWindow.h"

#include <LocalPeer.h>

#include <QAbstractSocket>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QWaitCondition>
#include <QWidget>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <io.h>
#else
#include <cerrno>
#include <csignal>
#include <signal.h>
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
    void onMessage(const QByteArray& msg, QByteArray* /*reply*/)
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
        QObject::connect(&peer, &LocalPeer::requestReceived, &collector,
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
            const QString sock_name = peer.socketPath();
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
        const int launch_rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"-l"_s, u"demo"_s}, nullptr);
        slow_peer.stop();

        if (rc != 0)
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartSlowPeer]: expected exit 0, got "
                         "%d\n",
                         rc);
            return false;
        }
        if (launch_rc != 0)
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartSlowPeer/-l]: expected exit 0, got "
                         "%d\n",
                         launch_rc);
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
            const QString sock_name = lock_holder.socketPath();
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

class PeerRequestClientThread : public QThread
{
public:
    PeerRequestClientThread(const ApplicationId& app_id, QByteArray payload,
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

    qint64 elapsedMs() const noexcept
    {
        return m_elapsed_ms;
    }

protected:
    void run() override
    {
        QElapsedTimer timer;
        timer.start();
        LocalPeer sender(nullptr, m_app_id);
        m_status =
            sender.sendRequestToExisting(m_payload, m_reply, m_timeout_ms);
        m_elapsed_ms = timer.elapsed();
    }

private:
    ApplicationId m_app_id;
    QByteArray m_payload;
    int m_timeout_ms = 0;
    LocalPeerRequestStatus m_status = LocalPeerRequestStatus::Failed;
    QByteArray m_reply;
    qint64 m_elapsed_ms = -1;
};

class DialogPeerDriver : public QObject
{
    Q_OBJECT

public:
    DialogPeerDriver(Application* app, const ApplicationId& app_id,
                     const QByteArray& payload, int client_timeout_ms)
        : QObject(app),
          m_app(app),
          m_client(app_id, payload, client_timeout_ms)
    {
    }

    void start()
    {
        m_timer.start();
        m_client.start();
        QTimer::singleShot(30, this, &DialogPeerDriver::poll);
    }

    LocalPeerRequestStatus status() const noexcept
    {
        return m_client.status();
    }

    const QByteArray& reply() const noexcept
    {
        return m_client.reply();
    }

    qint64 elapsedMs() const noexcept
    {
        return m_client.elapsedMs();
    }

    bool sawModalDialog() const noexcept
    {
        return m_saw_modal_dialog;
    }

private Q_SLOTS:
    void poll()
    {
        QWidget* modal = QApplication::activeModalWidget();
        if (modal)
        {
            m_saw_modal_dialog = true;
        }

        // Wait until the peer request client finishes (or times out) before
        // closing the modal dialog, proving whether the reply arrived while the
        // dialog was open or blocked until the dialog closed.
        if (m_client.isFinished())
        {
            m_client.wait();
            if (modal)
            {
                if (auto* dlg = qobject_cast<QDialog*>(modal))
                {
                    dlg->done(QDialog::Rejected);
                }
                else
                {
                    modal->close();
                }
            }
            if (m_saw_modal_dialog || m_timer.elapsed() > 1500)
            {
                QTimer::singleShot(50, this, &DialogPeerDriver::finishQuit);
                return;
            }
        }
        else if (m_timer.elapsed() > 3000)
        {
            if (modal)
            {
                modal->close();
            }
        }
        QTimer::singleShot(30, this, &DialogPeerDriver::poll);
    }

    void finishQuit()
    {
        if (QWidget* modal = QApplication::activeModalWidget())
        {
            if (auto* dlg = qobject_cast<QDialog*>(modal))
            {
                dlg->done(QDialog::Rejected);
            }
            else
            {
                modal->close();
            }
        }
        m_app->closeAllWindows();
        QCoreApplication::exit(0);
    }

private:
    Application* m_app = nullptr;
    PeerRequestClientThread m_client;
    QElapsedTimer m_timer;
    bool m_saw_modal_dialog = false;
};

#ifndef Q_OS_WIN
class SecondLaunchWhileDialogOpenDriver : public QObject
{
    Q_OBJECT

public:
    SecondLaunchWhileDialogOpenDriver(Application* app,
                                      const ApplicationId& app_id,
                                      const QByteArray& first_payload,
                                      const QByteArray& second_payload,
                                      QString marker_file)
        : QObject(app),
          m_app(app),
          m_first_client(app_id, first_payload, 1000),
          m_second_client(app_id, second_payload, 1000),
          m_marker_file(std::move(marker_file))
    {
    }

    void start()
    {
        m_timer.start();
        m_first_client.start();
        QTimer::singleShot(30, this, &SecondLaunchWhileDialogOpenDriver::poll);
    }

    LocalPeerRequestStatus secondStatus() const noexcept
    {
        return m_second_client.status();
    }

    const QByteArray& secondReply() const noexcept
    {
        return m_second_client.reply();
    }

    bool startedWhileDialogOpen() const noexcept
    {
        return m_started_while_dialog_open;
    }

private Q_SLOTS:
    void poll()
    {
        QWidget* modal = QApplication::activeModalWidget();
        if (!m_second_started && m_first_client.isFinished() && modal)
        {
            m_first_client.wait();
            m_second_started = true;
            m_second_timer.start();
            m_second_client.start();
        }
        if (m_second_started && QFileInfo::exists(m_marker_file) && modal)
        {
            m_started_while_dialog_open = true;
            if (m_second_client.isFinished())
            {
                m_second_client.wait();
                closeModalAndQuit();
                return;
            }
        }
        if ((m_second_started && m_second_timer.elapsed() > 5000) ||
            m_timer.elapsed() > 10000)
        {
            if (m_first_client.isRunning())
            {
                m_first_client.wait();
            }
            if (m_second_started && m_second_client.isRunning())
            {
                m_second_client.wait();
            }
            closeModalAndQuit();
            return;
        }
        QTimer::singleShot(30, this, &SecondLaunchWhileDialogOpenDriver::poll);
    }

    void closeModalAndQuit()
    {
        if (QWidget* modal = QApplication::activeModalWidget())
        {
            if (auto* dlg = qobject_cast<QDialog*>(modal))
            {
                dlg->done(QDialog::Rejected);
            }
            else
            {
                modal->close();
            }
        }
        m_app->closeAllWindows();
        QCoreApplication::exit(0);
    }

private:
    Application* m_app = nullptr;
    PeerRequestClientThread m_first_client;
    PeerRequestClientThread m_second_client;
    QString m_marker_file;
    QElapsedTimer m_timer;
    QElapsedTimer m_second_timer;
    bool m_second_started = false;
    bool m_started_while_dialog_open = false;
};
#endif

bool writeFakeOfflineAccount(const QString& data_dir);
bool writeFakeLaunchInstance(const QString& data_dir, const QString& id,
                             const QString& name, const QString& java_path,
                             const QByteArray& extra_cfg = QByteArray());
#ifndef Q_OS_WIN
bool writeExecutableScript(const QString& path, const QByteArray& content);
#endif

bool test_peerInteractiveLaunchAndImportReplyBeforeDialog()
{
    // Place the data dir outside QDir::tempPath() so MainWindow's startup
    // checkInstancePathForProblems() does not open a modal warning dialog.
    QTemporaryDir tmp(QDir::currentPath() + u"/cliapp-dialog-XXXXXX"_s);
    if (!tmp.isValid())
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            tmp.path() + u"/polymc.cfg"_s,
            QByteArray("[General]\n"
                       "Language=en_US\n"
                       "AutomaticJava=true\n"
                       "FlameKeyShouldBeFetchedOnStartup=false\n")))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            tmp.path() + u"/instances/badjvm/instance.cfg"_s,
            QByteArray("InstanceType=OneSix\n"
                       "name=Bad JVM\n"
                       "OverrideJavaArgs=true\n"
                       "JvmArgs=-Xmx2G\n")))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            tmp.path() + u"/instances/badjvm/mmc-pack.json"_s,
            QByteArray(R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true}]})")))
    {
        return false;
    }
    const QString dummy_zip = tmp.path() + u"/pack.zip"_s;
    if (!writeFileWithPastMtime(dummy_zip, QByteArray("not-a-zip")))
    {
        return false;
    }

    const QString saved_cwd = QDir::currentPath();
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    // 1) Interactive launch whose JVM args trigger a modal QMessageBox must
    // reply immediately instead of timing out the peer caller.
    {
        ApplicationMessage launch_msg;
        launch_msg.command = u"launch"_s;
        launch_msg.args.insert(u"id"_s, u"badjvm"_s);

        LocalPeerRequestStatus status = LocalPeerRequestStatus::Failed;
        QByteArray raw_reply;
        bool saw_dialog = false;
        qint64 elapsed_ms = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                std::fprintf(stderr,
                             "FAIL [peerInteractiveLaunchDialog]: expected "
                             "StartingUp, got %d\n",
                             static_cast<int>(app.status()));
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            DialogPeerDriver driver(&app, app_id, launch_msg.serialize(), 1000);
            driver.start();
            app.exec();
            status = driver.status();
            raw_reply = driver.reply();
            saw_dialog = driver.sawModalDialog();
            elapsed_ms = driver.elapsedMs();
        }
        QDir::setCurrent(saved_cwd);

        ApplicationMessageReply parsed;
        if (status != LocalPeerRequestStatus::Ok || !parsed.parse(raw_reply) ||
            !parsed.ok || parsed.exit_code != 0 || !saw_dialog)
        {
            std::fprintf(
                stderr,
                "FAIL [peerInteractiveLaunchDialog]: status=%d ok=%d code=%d "
                "saw_dialog=%d elapsed=%lldms reply=%s\n",
                static_cast<int>(status), parsed.ok ? 1 : 0, parsed.exit_code,
                saw_dialog ? 1 : 0, elapsed_ms,
                raw_reply.constData());
            return false;
        }
    }

    // 2) Import peer message whose NewInstanceDialog is modal must also reply
    // immediately before opening the dialog.
    {
        ApplicationMessage import_msg;
        import_msg.command = u"import"_s;
        import_msg.args.insert(u"path"_s, dummy_zip);

        LocalPeerRequestStatus status = LocalPeerRequestStatus::Failed;
        QByteArray raw_reply;
        bool saw_dialog = false;
        qint64 elapsed_ms = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                std::fprintf(stderr,
                             "FAIL [peerImportDialog]: expected StartingUp, "
                             "got %d\n",
                             static_cast<int>(app.status()));
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            DialogPeerDriver driver(&app, app_id, import_msg.serialize(), 1000);
            driver.start();
            app.exec();
            status = driver.status();
            raw_reply = driver.reply();
            saw_dialog = driver.sawModalDialog();
            elapsed_ms = driver.elapsedMs();
        }
        QDir::setCurrent(saved_cwd);

        ApplicationMessageReply parsed;
        if (status != LocalPeerRequestStatus::Ok || !parsed.parse(raw_reply) ||
            !parsed.ok || parsed.exit_code != 0 || !saw_dialog)
        {
            std::fprintf(
                stderr,
                "FAIL [peerImportDialog]: status=%d ok=%d code=%d "
                "saw_dialog=%d elapsed=%lldms reply=%s\n",
                static_cast<int>(status), parsed.ok ? 1 : 0, parsed.exit_code,
                saw_dialog ? 1 : 0, elapsed_ms,
                raw_reply.constData());
            return false;
        }
    }

#ifndef Q_OS_WIN
    // 3) Leaving badjvm's modal warning dialog open must NOT hold back a later
    // interactive launch for another instance.
    {
        const QString marker_file = tmp.path() + u"/goodinst.started"_s;
        const QString good_java = tmp.path() + u"/good-java.sh"_s;
        const QByteArray good_script =
            u"#!/bin/sh\n"
                    "for arg in \"$@\"; do\n"
                    "  case \"$arg\" in\n"
                    "    *JavaCheck.jar)\n"
                    "      echo os.arch=amd64\n"
                    "      echo java.version=21.0.1\n"
                    "      echo java.vendor=FakeVendor\n"
                    "      exit 0\n"
                    "      ;;\n"
                    "  esac\n"
                    "done\n"
                    "echo started > \"%1\"\n"
                    "exit 0\n"_s
                .arg(marker_file)
                .toUtf8();
        if (!writeExecutableScript(good_java, good_script) ||
            !writeFakeOfflineAccount(tmp.path()) ||
            !writeFakeLaunchInstance(tmp.path(), u"goodinst"_s, u"Good Inst"_s,
                                     good_java))
        {
            return false;
        }

        ApplicationMessage first_msg;
        first_msg.command = u"launch"_s;
        first_msg.args.insert(u"id"_s, u"badjvm"_s);

        ApplicationMessage second_msg;
        second_msg.command = u"launch"_s;
        second_msg.args.insert(u"id"_s, u"goodinst"_s);
        second_msg.args.insert(u"mode"_s, u"offline"_s);

        LocalPeerRequestStatus second_status = LocalPeerRequestStatus::Failed;
        QByteArray second_reply;
        bool started_while_open = false;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SecondLaunchWhileDialogOpenDriver driver(
                &app, app_id, first_msg.serialize(), second_msg.serialize(),
                marker_file);
            driver.start();
            app.exec();
            second_status = driver.secondStatus();
            second_reply = driver.secondReply();
            started_while_open = driver.startedWhileDialogOpen();
        }
        QDir::setCurrent(saved_cwd);

        ApplicationMessageReply parsed;
        if (second_status != LocalPeerRequestStatus::Ok ||
            !parsed.parse(second_reply) || !parsed.ok || !started_while_open)
        {
            std::fprintf(
                stderr,
                "FAIL [peerSecondLaunchWhileDialogOpen]: status=%d ok=%d "
                "started=%d reply=%s\n",
                static_cast<int>(second_status), parsed.ok ? 1 : 0,
                started_while_open ? 1 : 0, second_reply.constData());
            return false;
        }
    }
#endif

    std::fprintf(stderr, "PASS [peerInteractiveLaunchAndImportReplyBeforeDialog]\n");
    return true;
}

bool writeFakeOfflineAccount(const QString& data_dir)
{
    const QByteArray accounts_json(R"({
    "accounts": [
        {
            "active": true,
            "entitlement": {
                "canPlayMinecraft": true,
                "ownsMinecraft": true
            },
            "profile": {
                "capes": [],
                "id": "11111111222233334444555566667777",
                "name": "FakePlayer",
                "skin": {
                    "id": "",
                    "url": "",
                    "variant": ""
                }
            },
            "type": "Offline",
            "ygg": {
                "extra": {
                    "clientToken": "00000000111122223333444455556666",
                    "userName": "FakePlayer"
                },
                "iat": 1700000000,
                "token": "offline"
            }
        }
    ],
    "formatVersion": 3
})");
    return writeFileWithPastMtime(data_dir + u"/accounts.json"_s, accounts_json);
}

bool writeFakeLaunchInstance(const QString& data_dir, const QString& id,
                             const QString& name, const QString& java_path,
                             const QByteArray& extra_cfg)
{
    const QByteArray asset_json("{\"objects\":{}}");
    if (!writeFileWithPastMtime(data_dir + u"/assets/indexes/fake.json"_s,
                                asset_json))
    {
        return false;
    }
    const QString asset_sha1 = QString::fromLatin1(
        QCryptographicHash::hash(asset_json, QCryptographicHash::Sha1).toHex());
    const QString inst_root = data_dir + u"/instances/"_s + id;
    if (!QDir().mkpath(inst_root + u"/.minecraft"_s))
    {
        return false;
    }
    static const char k_empty_zip[22] = {
        'P', 'K', 5, 6, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    if (!writeFileWithPastMtime(
            inst_root + u"/libraries/minecraft-1.20.4-client.jar"_s,
            QByteArray(k_empty_zip, sizeof(k_empty_zip))))
    {
        return false;
    }
    const QByteArray cfg =
        u"InstanceType=OneSix\n"
                "name=%1\n"
                "OverrideJavaLocation=true\n"
                "JavaPath=%2\n"
                "AutoDetectJava=false\n"
                "MCLaunchMethod=DirectJava\n"_s
            .arg(name, java_path)
            .toUtf8() +
        extra_cfg;
    if (!writeFileWithPastMtime(inst_root + u"/instance.cfg"_s, cfg))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            inst_root + u"/mmc-pack.json"_s,
            QByteArray(
                R"({"components":[{"cachedName":"Minecraft","cachedVersion":"1.20.4","important":true,"uid":"net.minecraft","version":"1.20.4"}],"formatVersion":1})")))
    {
        return false;
    }
    const QByteArray patch =
        uR"({"formatVersion":1,"name":"Minecraft","uid":"net.minecraft","version":"1.20.4","type":"release","releaseTime":"2023-12-07T00:00:00+00:00","mainClass":"net.minecraft.client.main.Main","minecraftArguments":"--username ${auth_player_name}","assetIndex":{"id":"fake","sha1":"%1","size":%2,"totalSize":0,"url":"https://example.invalid/fake.json"},"mainJar":{"MMC-filename":"minecraft-1.20.4-client.jar","MMC-hint":"local","name":"com.mojang:minecraft:1.20.4:client"},"libraries":[]})"_s
            .arg(asset_sha1, QString::number(asset_json.size()))
            .toUtf8();
    return writeFileWithPastMtime(inst_root + u"/patches/net.minecraft.json"_s,
                                  patch);
}

#ifndef Q_OS_WIN
struct SignalStep
{
    QString wait_file;
    int sig = SIGTERM;
    int verify_alive_after_ms = 0;
    bool stop_child_first = false;
};

class SignalSequenceDriver : public QObject
{
    Q_OBJECT

public:
    SignalSequenceDriver(QList<SignalStep> steps, QObject* parent = nullptr)
        : QObject(parent), m_steps(std::move(steps))
    {
    }

    void start()
    {
        m_step_timer.start();
        QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
    }

    qint64 observedPid(qsizetype step_index = 0) const noexcept
    {
        if (step_index < 0 || step_index >= m_observed_pids.size())
        {
            return -1;
        }
        return m_observed_pids.at(step_index);
    }

    bool aliveChecksPassed() const noexcept
    {
        return m_alive_checks_passed;
    }

    bool allStepsSent() const noexcept
    {
        return m_step_index >= m_steps.size() && !m_waiting_alive_check &&
               !m_waiting_stop_settle;
    }

public Q_SLOTS:
    void sendFallbackSigterm()
    {
        std::raise(SIGTERM);
    }

private Q_SLOTS:
    void poll()
    {
        if (m_waiting_stop_settle)
        {
            if (m_stop_timer.elapsed() < 50)
            {
                QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
                return;
            }
            m_waiting_stop_settle = false;
            const SignalStep& step = m_steps.at(m_step_index);
            finishSignalStep(step, m_stop_pid);
            return;
        }

        if (m_waiting_alive_check)
        {
            if (m_alive_timer.elapsed() < m_pending_alive_ms)
            {
                QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
                return;
            }
            const qint64 pid = m_pending_alive_pid;
            if (pid <= 0 ||
                (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH))
            {
                m_alive_checks_passed = false;
            }
            m_waiting_alive_check = false;
            ++m_step_index;
            m_step_timer.restart();
        }

        if (m_step_index >= m_steps.size())
        {
            return;
        }

        const SignalStep& step = m_steps.at(m_step_index);
        QFile file(step.wait_file);
        if (file.open(QIODevice::ReadOnly))
        {
            bool ok = false;
            const qint64 pid =
                QString::fromUtf8(file.readAll()).trimmed().toLongLong(&ok);
            if (ok && pid > 0)
            {
                m_observed_pids.append(pid);
                if (step.stop_child_first)
                {
                    ::kill(static_cast<pid_t>(pid), SIGSTOP);
                    m_waiting_stop_settle = true;
                    m_stop_pid = pid;
                    m_stop_timer.start();
                    QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
                    return;
                }
                finishSignalStep(step, pid);
                return;
            }
        }
        if (m_step_timer.elapsed() < 5000)
        {
            QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
        }
    }

private:
    void finishSignalStep(const SignalStep& step, qint64 pid)
    {
        std::raise(step.sig);
        if (step.verify_alive_after_ms > 0)
        {
            m_waiting_alive_check = true;
            m_pending_alive_pid = pid;
            m_pending_alive_ms = step.verify_alive_after_ms;
            m_alive_timer.start();
            QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
            return;
        }
        ++m_step_index;
        m_step_timer.restart();
        if (m_step_index < m_steps.size())
        {
            QTimer::singleShot(20, this, &SignalSequenceDriver::poll);
        }
    }

    QList<SignalStep> m_steps;
    qsizetype m_step_index = 0;
    QElapsedTimer m_step_timer;
    QElapsedTimer m_alive_timer;
    QElapsedTimer m_stop_timer;
    bool m_waiting_alive_check = false;
    bool m_waiting_stop_settle = false;
    qint64 m_pending_alive_pid = -1;
    qint64 m_stop_pid = -1;
    int m_pending_alive_ms = 0;
    bool m_alive_checks_passed = true;
    QList<qint64> m_observed_pids;
};

bool waitPidGone(qint64 pid, int retries = 30)
{
    if (pid <= 0)
    {
        return true;
    }
    for (int i = 0; i < retries; ++i)
    {
        if (::kill(static_cast<pid_t>(pid), 0) != 0 && errno == ESRCH)
        {
            return true;
        }
        QThread::msleep(20);
    }
    if (::kill(static_cast<pid_t>(pid), 0) == 0 || errno != ESRCH)
    {
        ::kill(static_cast<pid_t>(pid), SIGKILL);
        return false;
    }
    return true;
}

bool writeExecutableScript(const QString& path, const QByteArray& content)
{
    return writeFileWithPastMtime(path, content) &&
           QFile::setPermissions(
               path, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                         QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                         QFileDevice::ExeGroup);
}
#endif

bool test_launchStartInterruptAndNameLookup()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString save_java = tmp.path() + u"/save-java.sh"_s;
    const QString ignore_java = tmp.path() + u"/ignore-java.sh"_s;
    const QString default_term_java = tmp.path() + u"/default-term-java.sh"_s;
    const QString slow_check_java = tmp.path() + u"/slow-check-java.sh"_s;
    const QString fast_java = tmp.path() + u"/fast-java.sh"_s;
    const QString pre_cmd = tmp.path() + u"/pre-cmd.sh"_s;
    const QString post_cmd = tmp.path() + u"/post-cmd.sh"_s;
    const QString check_pre_cmd = tmp.path() + u"/check-pre-cmd.sh"_s;
    const QString check_post_cmd = tmp.path() + u"/check-post-cmd.sh"_s;
    const QString pid_file = tmp.path() + u"/game.pid"_s;
    const QString save_log = tmp.path() + u"/save.log"_s;
    const QString pre_pid_file = tmp.path() + u"/pre.pid"_s;
    const QString post_pid_file = tmp.path() + u"/post.pid"_s;
    const QString post_log = tmp.path() + u"/post.log"_s;
    const QString check_pid_file = tmp.path() + u"/check.pid"_s;
    const QString check_marker = tmp.path() + u"/check-ran.log"_s;
    const QString pgid_file = tmp.path() + u"/game.pgid"_s;

    const QByteArray save_script =
        u"#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  case \"$arg\" in\n"
                "    *JavaCheck.jar)\n"
                "      echo os.arch=amd64\n"
                "      echo java.version=21.0.1\n"
                "      echo java.vendor=FakeVendor\n"
                "      exit 0\n"
                "      ;;\n"
                "  esac\n"
                "done\n"
                "child=\"\"\n"
                "on_stop() {\n"
                "  [ -n \"$child\" ] && kill \"$child\" 2>/dev/null || true\n"
                "  echo save-begin >> \"%1\"\n"
                "  sleep 0.5\n"
                "  echo save-done >> \"%1\"\n"
                "  exit 0\n"
                "}\n"
                "trap on_stop TERM INT\n"
                "ps -o pgid= -p $$ > \"%2\" 2>/dev/null || true\n"
                "echo $$ > \"%3\"\n"
                "sleep 30 &\n"
                "child=$!\n"
                "wait \"$child\"\n"_s
            .arg(save_log, pgid_file, pid_file)
            .toUtf8();
    const QByteArray ignore_script =
        u"#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  case \"$arg\" in\n"
                "    *JavaCheck.jar)\n"
                "      echo os.arch=amd64\n"
                "      echo java.version=21.0.1\n"
                "      echo java.vendor=FakeVendor\n"
                "      exit 0\n"
                "      ;;\n"
                "  esac\n"
                "done\n"
                "trap '' TERM INT\n"
                "echo $$ > \"%1\"\n"
                "exec sleep 30\n"_s
            .arg(pid_file)
            .toUtf8();
    const QByteArray fast_script =
        QByteArray("#!/bin/sh\n"
                   "for arg in \"$@\"; do\n"
                   "  case \"$arg\" in\n"
                   "    *JavaCheck.jar)\n"
                   "      echo os.arch=amd64\n"
                   "      echo java.version=21.0.1\n"
                   "      echo java.vendor=FakeVendor\n"
                   "      exit 0\n"
                   "      ;;\n"
                   "  esac\n"
                   "done\n"
                   "exit 0\n");
    const QByteArray pre_script =
        u"#!/bin/sh\n"
                "echo $$ > \"%1\"\n"
                "exec sleep 30\n"_s
            .arg(pre_pid_file)
            .toUtf8();
    const QByteArray post_script =
        u"#!/bin/sh\n"
                "echo $$ > \"%1\"\n"
                "echo post-begin >> \"%2\"\n"
                "sleep 0.6\n"
                "echo post-done >> \"%2\"\n"
                "exit 0\n"_s
            .arg(post_pid_file, post_log)
            .toUtf8();
    const QByteArray default_term_script =
        u"#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  case \"$arg\" in\n"
                "    *JavaCheck.jar)\n"
                "      echo os.arch=amd64\n"
                "      echo java.version=21.0.1\n"
                "      echo java.vendor=FakeVendor\n"
                "      exit 0\n"
                "      ;;\n"
                "  esac\n"
                "done\n"
                "trap - TERM\n"
                "echo $$ > \"%1\"\n"
                "exec sleep 30\n"_s
            .arg(pid_file)
            .toUtf8();
    const QByteArray slow_check_script =
        u"#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  case \"$arg\" in\n"
                "    *JavaCheck.jar)\n"
                "      echo $$ > \"%1\"\n"
                "      sleep 0.6\n"
                "      echo os.arch=amd64\n"
                "      echo java.version=21.0.1\n"
                "      echo java.vendor=FakeVendor\n"
                "      exit 0\n"
                "      ;;\n"
                "  esac\n"
                "done\n"
                "echo game-ran >> \"%2\"\n"
                "exit 0\n"_s
            .arg(check_pid_file, check_marker)
            .toUtf8();
    const QByteArray check_pre_script =
        u"#!/bin/sh\n"
                "echo pre-ran >> \"%1\"\n"
                "exit 0\n"_s
            .arg(check_marker)
            .toUtf8();
    const QByteArray check_post_script =
        u"#!/bin/sh\n"
                "echo post-ran >> \"%1\"\n"
                "exit 0\n"_s
            .arg(check_marker)
            .toUtf8();

#ifndef Q_OS_WIN
    if (!writeExecutableScript(save_java, save_script) ||
        !writeExecutableScript(ignore_java, ignore_script) ||
        !writeExecutableScript(default_term_java, default_term_script) ||
        !writeExecutableScript(slow_check_java, slow_check_script) ||
        !writeExecutableScript(fast_java, fast_script) ||
        !writeExecutableScript(pre_cmd, pre_script) ||
        !writeExecutableScript(post_cmd, post_script) ||
        !writeExecutableScript(check_pre_cmd, check_pre_script) ||
        !writeExecutableScript(check_post_cmd, check_post_script))
    {
        return false;
    }
#endif
    if (!writeFakeOfflineAccount(tmp.path()) ||
        !writeFakeLaunchInstance(tmp.path(), u"fake-mc"_s, u"Fake MC"_s,
                                 save_java) ||
        !writeFakeLaunchInstance(tmp.path(), u"ignore-mc"_s, u"Ignore MC"_s,
                                 ignore_java) ||
        !writeFakeLaunchInstance(tmp.path(), u"default-term-mc"_s,
                                 u"Default Term MC"_s, default_term_java) ||
        !writeFakeLaunchInstance(
            tmp.path(), u"check-mc"_s, u"Check MC"_s, slow_check_java,
            u"OverrideCommands=true\nPreLaunchCommand=%1\n"
                    "PostExitCommand=%2\n"_s
                .arg(check_pre_cmd, check_post_cmd)
                .toUtf8()) ||
        !writeFakeLaunchInstance(
            tmp.path(), u"pre-mc"_s, u"Pre MC"_s, fast_java,
            u"OverrideCommands=true\nPreLaunchCommand=%1\n"_s
                .arg(pre_cmd)
                .toUtf8()) ||
        !writeFakeLaunchInstance(
            tmp.path(), u"post-mc"_s, u"Post MC"_s, fast_java,
            u"OverrideCommands=true\nPostExitCommand=%1\n"_s
                .arg(post_cmd)
                .toUtf8()) ||
        !writeFakeLaunchInstance(
            tmp.path(), u"save-post-mc"_s, u"Save Post MC"_s, save_java,
            u"OverrideCommands=true\nPostExitCommand=%1\n"_s
                .arg(post_cmd)
                .toUtf8()) ||
        !writeFakeLaunchInstance(tmp.path(), u"dup-a"_s, u"Shared Name"_s,
                                 fast_java) ||
        !writeFakeLaunchInstance(tmp.path(), u"dup-b"_s, u"Shared Name"_s,
                                 fast_java))
    {
        return false;
    }

    // 1) Ambiguous display name returns UsageError (2) listing both IDs.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"start"_s, u"Shared Name"_s, u"--offline"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::UsageError) ||
            err.error != QJsonParseError::NoError ||
            err_obj.value("code"_L1).toString() != "usage-error"_L1 ||
            !err_obj.value("message"_L1).toString().contains("dup-a"_L1) ||
            !err_obj.value("message"_L1).toString().contains("dup-b"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartAmbiguousName]: rc=%d out=%s\n", rc,
                out.constData());
            return false;
        }
    }

#ifndef Q_OS_WIN
    const QString saved_cwd = QDir::currentPath();

    // 2) First SIGTERM / SIGINT while game runs asks it to terminate cleanly
    //    (via QProcess::terminate()) and waits so slow-saving games finish.
    for (const int sig : {SIGTERM, SIGINT})
    {
        QFile::remove(pid_file);
        QFile::remove(save_log);
        QFile::remove(pgid_file);
        StdoutCapture capture;
        int rc = -1;
        qint64 game_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"Fake MC"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                std::fprintf(stderr,
                             "FAIL [launchStartGracefulStop sig=%d]: status=%d "
                             "exit=%d\n",
                             sig, static_cast<int>(app.status()),
                             app.exitCode());
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{pid_file, sig, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            game_pid = driver.observedPid();
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(game_pid);

        QFile log_f(save_log);
        const QByteArray saved_text =
            log_f.open(QIODevice::ReadOnly) ? log_f.readAll() : QByteArray();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject obj = doc.object();
        if (rc != 0 || game_pid <= 0 || !gone ||
            err.error != QJsonParseError::NoError ||
            obj.value("instance"_L1).toString() != "fake-mc"_L1 ||
            !obj.value("launched"_L1).toBool() ||
            obj.value("gameExitCode"_L1).toInt(-1) != 0 ||
            !saved_text.contains("save-begin") ||
            !saved_text.contains("save-done"))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartGracefulStop sig=%d]: rc=%d pid=%lld gone=%d "
                "save=%s out=%s\n",
                sig, rc, game_pid, gone ? 1 : 0, saved_text.constData(),
                out.constData());
            return false;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        QFile pgid_f(pgid_file);
        const QByteArray pgid_raw =
            pgid_f.open(QIODevice::ReadOnly) ? pgid_f.readAll().trimmed()
                                             : QByteArray();
        bool pgid_ok = false;
        const qint64 game_pgid = pgid_raw.toLongLong(&pgid_ok);
        if (!pgid_ok || game_pgid == static_cast<qint64>(::getpgrp()))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartSeparatePgrp sig=%d]: game_pgid=%lld "
                "self_pgid=%lld\n",
                sig, game_pgid, static_cast<long long>(::getpgrp()));
            return false;
        }
#endif
    }

    // 3) Game ignoring first signal stays alive on 1st signal and is killed on
    //    2nd signal via abortNow(), reporting "was killed".
    {
        QFile::remove(pid_file);
        StdoutCapture capture;
        int rc = -1;
        qint64 game_pid = -1;
        bool stayed_alive = false;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"ignore-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver(
                {{pid_file, SIGTERM, 250}, {pid_file, SIGTERM, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            game_pid = driver.observedPid(0);
            stayed_alive = driver.aliveChecksPassed() && driver.allStepsSent();
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(game_pid);

        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || !stayed_alive ||
            !gone || err.error != QJsonParseError::NoError ||
            details.value("aborted"_L1).toBool() != true ||
            details.value("crashed"_L1).toBool() != false ||
            !err_obj.value("message"_L1).toString().contains("was killed"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartSecondSignalKills]: rc=%d alive=%d gone=%d "
                "out=%s\n",
                rc, stayed_alive ? 1 : 0, gone ? 1 : 0, out.constData());
            return false;
        }
    }

    // 4) Pre-launch command is aborted immediately on first signal and game
    //    never starts.
    {
        QFile::remove(pre_pid_file);
        StdoutCapture capture;
        int rc = -1;
        qint64 pre_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"pre-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{pre_pid_file, SIGTERM, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            pre_pid = driver.observedPid(0);
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(pre_pid);

        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || pre_pid <= 0 ||
            !gone || err.error != QJsonParseError::NoError ||
            details.value("launched"_L1).toBool() ||
            !details.value("aborted"_L1).toBool())
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartPreLaunchAbort]: rc=%d pid=%lld gone=%d "
                "out=%s\n",
                rc, pre_pid, gone ? 1 : 0, out.constData());
            return false;
        }
    }

    // 5) After game exits 0, first signal during post-exit command waits so
    //    the post-exit script finishes cleanly.
    {
        QFile::remove(post_pid_file);
        QFile::remove(post_log);
        StdoutCapture capture;
        int rc = -1;
        qint64 post_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"post-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{post_pid_file, SIGTERM, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            post_pid = driver.observedPid(0);
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        waitPidGone(post_pid);

        QFile log_f(post_log);
        const QByteArray post_text =
            log_f.open(QIODevice::ReadOnly) ? log_f.readAll() : QByteArray();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        if (rc != 0 || err.error != QJsonParseError::NoError ||
            doc.object().value("gameExitCode"_L1).toInt(-1) != 0 ||
            !post_text.contains("post-done"))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartPostExitFirstSignalWaits]: rc=%d post=%s "
                "out=%s\n",
                rc, post_text.constData(), out.constData());
            return false;
        }
    }

    // 6) After game exits 0, two signals during post-exit command stop it on
    //    the 2nd signal and do NOT falsely report that the game "was killed".
    {
        QFile::remove(post_pid_file);
        QFile::remove(post_log);
        StdoutCapture capture;
        int rc = -1;
        qint64 post_pid = -1;
        bool stayed_alive = false;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"post-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver(
                {{post_pid_file, SIGTERM, 200}, {post_pid_file, SIGTERM, 0}},
                &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            post_pid = driver.observedPid(0);
            stayed_alive = driver.aliveChecksPassed() && driver.allStepsSent();
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(post_pid);

        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        const QString msg = err_obj.value("message"_L1).toString();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || !stayed_alive ||
            !gone || err.error != QJsonParseError::NoError ||
            details.value("gameExitCode"_L1).toInt(-1) != 0 ||
            !details.value("aborted"_L1).toBool() ||
            msg.contains("was killed"_L1) ||
            !msg.contains("Post-Launch command was aborted"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartPostExitSecondSignalAborts]: rc=%d alive=%d "
                "gone=%d out=%s\n",
                rc, stayed_alive ? 1 : 0, gone ? 1 : 0, out.constData());
            return false;
        }
    }

    // 7) Signal stops slow-saving game, watcher stays installed during
    //    post-exit: 1st post-exit signal waits, 2nd stops it with one JSON.
    {
        QFile::remove(pid_file);
        QFile::remove(save_log);
        QFile::remove(post_pid_file);
        QFile::remove(post_log);
        StdoutCapture capture;
        int rc = -1;
        qint64 post_pid = -1;
        bool stayed_alive = false;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"save-post-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{pid_file, SIGTERM, 0},
                                         {post_pid_file, SIGTERM, 200},
                                         {post_pid_file, SIGTERM, 0}},
                                        &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            post_pid = driver.observedPid(1);
            stayed_alive = driver.aliveChecksPassed() && driver.allStepsSent();
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(post_pid);

        QFile save_f(save_log);
        const QByteArray saved_text =
            save_f.open(QIODevice::ReadOnly) ? save_f.readAll() : QByteArray();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || !stayed_alive ||
            !gone || err.error != QJsonParseError::NoError ||
            !saved_text.contains("save-done") ||
            details.value("gameExitCode"_L1).toInt(-1) != 0 ||
            !details.value("aborted"_L1).toBool() ||
            err_obj.value("message"_L1).toString().contains("was killed"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartGameThenPostExitSignals]: rc=%d alive=%d "
                "gone=%d save=%s out=%s\n",
                rc, stayed_alive ? 1 : 0, gone ? 1 : 0, saved_text.constData(),
                out.constData());
            return false;
        }
    }

    // 8) Signal during non-abortable CheckJava aborts once CheckJava ends
    //    without launching the game or running PostExitCommand (PreLaunchCommand
    //    runs before CheckJava in MinecraftLaunchBuilder).
    {
        QFile::remove(check_pid_file);
        QFile::remove(check_marker);
        StdoutCapture capture;
        int rc = -1;
        qint64 check_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"check-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{check_pid_file, SIGTERM, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            check_pid = driver.observedPid(0);
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(check_pid);

        QFile marker_f(check_marker);
        const QByteArray marker_text = marker_f.open(QIODevice::ReadOnly)
                                           ? marker_f.readAll()
                                           : QByteArray();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || check_pid <= 0 ||
            !gone || err.error != QJsonParseError::NoError ||
            marker_text.contains("game-ran") ||
            marker_text.contains("post-ran") ||
            details.value("launched"_L1).toBool() ||
            !details.value("aborted"_L1).toBool() ||
            err_obj.value("message"_L1).toString().contains("was killed"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartCheckJavaAbort]: rc=%d pid=%lld gone=%d "
                "marker=%s out=%s\n",
                rc, check_pid, gone ? 1 : 0, marker_text.constData(),
                out.constData());
            return false;
        }
    }

    // 9) First SIGTERM against a child with default SIGTERM handling reports
    //    aborted (not crashed).
    {
        QFile::remove(pid_file);
        StdoutCapture capture;
        int rc = -1;
        qint64 game_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"default-term-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{pid_file, SIGTERM, 0}}, &app);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            game_pid = driver.observedPid(0);
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(game_pid);

        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        const QString msg = err_obj.value("message"_L1).toString();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) || game_pid <= 0 ||
            !gone || err.error != QJsonParseError::NoError ||
            !details.value("launched"_L1).toBool() ||
            details.value("aborted"_L1).toBool() != true ||
            details.value("crashed"_L1).toBool() != false ||
            details.value("gameExitCode"_L1).toInt(0) != -1 ||
            !msg.contains("was killed"_L1) || msg.contains("crashed"_L1))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartDefaultSigtermNotCrash]: rc=%d pid=%lld "
                "gone=%d out=%s\n",
                rc, game_pid, gone ? 1 : 0, out.constData());
            return false;
        }
    }

    // 10) First SIGTERM wakes an externally stopped (SIGSTOP) game via SIGCONT
    //     so its SIGTERM handler can save and exit cleanly.
    {
        QFile::remove(pid_file);
        QFile::remove(save_log);
        StdoutCapture capture;
        int rc = -1;
        qint64 game_pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s,
                              u"launch"_s, u"start"_s, u"fake-mc"_s,
                              u"--offline"_s});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::Initialized)
            {
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            SignalSequenceDriver driver({{pid_file, SIGTERM, 0, true}}, &app);
            QTimer::singleShot(2000, &driver,
                               &SignalSequenceDriver::sendFallbackSigterm);
            driver.start();
            const int exec_code = app.exec();
            rc = exec_code != 0 ? exec_code : app.exitCode();
            game_pid = driver.observedPid(0);
        }
        QDir::setCurrent(saved_cwd);
        const QByteArray out = capture.readAll();
        const bool gone = waitPidGone(game_pid);

        QFile log_f(save_log);
        const QByteArray saved_text =
            log_f.open(QIODevice::ReadOnly) ? log_f.readAll() : QByteArray();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject obj = doc.object();
        if (rc != 0 || game_pid <= 0 || !gone ||
            err.error != QJsonParseError::NoError ||
            !obj.value("launched"_L1).toBool() ||
            obj.value("gameExitCode"_L1).toInt(-1) != 0 ||
            !saved_text.contains("save-begin") ||
            !saved_text.contains("save-done"))
        {
            std::fprintf(
                stderr,
                "FAIL [launchStartStoppedChildWakes]: rc=%d pid=%lld gone=%d "
                "save=%s out=%s\n",
                rc, game_pid, gone ? 1 : 0, saved_text.constData(),
                out.constData());
            return false;
        }
    }
#endif

    std::fprintf(stderr, "PASS [launchStartInterruptAndNameLookup]\n");
    return true;
}

#ifndef Q_OS_WIN
class ConsoleOnErrorPeerDriver : public QObject
{
    Q_OBJECT

public:
    ConsoleOnErrorPeerDriver(Application* app, const ApplicationId& app_id,
                             const QByteArray& payload)
        : QObject(app), m_app(app), m_client(app_id, payload, 2000)
    {
    }

    void start()
    {
        m_timer.start();
        m_client.start();
        QTimer::singleShot(30, this, &ConsoleOnErrorPeerDriver::poll);
    }

    LocalPeerRequestStatus status() const noexcept
    {
        return m_client.status();
    }

    const QByteArray& reply() const noexcept
    {
        return m_client.reply();
    }

    bool sawInstanceWindow() const noexcept
    {
        return m_saw_instance_window;
    }

private Q_SLOTS:
    void poll()
    {
        const auto widgets = QApplication::topLevelWidgets();
        for (QWidget* widget : widgets)
        {
            if (qobject_cast<InstanceWindow*>(widget) && widget->isVisible())
            {
                m_saw_instance_window = true;
                break;
            }
        }
        if (m_client.isFinished() &&
            (m_saw_instance_window || m_timer.elapsed() > 2500))
        {
            m_client.wait();
            m_app->closeAllWindows();
            QCoreApplication::exit(0);
            return;
        }
        QTimer::singleShot(30, this, &ConsoleOnErrorPeerDriver::poll);
    }

private:
    Application* m_app = nullptr;
    PeerRequestClientThread m_client;
    QElapsedTimer m_timer;
    bool m_saw_instance_window = false;
};

bool test_forwardedLaunchRespectsGuiWindowSettings()
{
    QTemporaryDir tmp(QDir::currentPath() + u"/cliapp-fwd-XXXXXX"_s);
    if (!tmp.isValid())
    {
        return false;
    }
    const QString fake_java = tmp.path() + u"/fake-java-exit7.sh"_s;
    const QByteArray script(
        "#!/bin/sh\n"
        "for arg in \"$@\"; do\n"
        "  case \"$arg\" in\n"
        "    *JavaCheck.jar)\n"
        "      echo os.arch=amd64\n"
        "      echo java.version=21.0.1\n"
        "      echo java.vendor=FakeVendor\n"
        "      exit 0\n"
        "      ;;\n"
        "  esac\n"
        "done\n"
        "exit 7\n");
    if (!writeFileWithPastMtime(fake_java, script) ||
        !QFile::setPermissions(
            fake_java, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                           QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                           QFileDevice::ExeGroup))
    {
        return false;
    }
    if (!writeFileWithPastMtime(
            tmp.path() + u"/polymc.cfg"_s,
            QByteArray("[General]\n"
                       "Language=en_US\n"
                       "AutomaticJava=true\n"
                       "FlameKeyShouldBeFetchedOnStartup=false\n"
                       "ShowConsole=false\n"
                       "ShowConsoleOnError=true\n")) ||
        !writeFakeOfflineAccount(tmp.path()) ||
        !writeFakeLaunchInstance(tmp.path(), u"fake-mc"_s, u"Fake MC"_s,
                                 fake_java))
    {
        return false;
    }

    const QString saved_cwd = QDir::currentPath();
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    ApplicationMessage msg;
    msg.command = u"launch"_s;
    msg.args.insert(u"id"_s, u"fake-mc"_s);
    msg.args.insert(u"mode"_s, u"offline"_s);
    msg.args.insert(u"noninteractive"_s, u"true"_s);

    LocalPeerRequestStatus status = LocalPeerRequestStatus::Failed;
    QByteArray raw_reply;
    bool saw_console = false;
    {
        ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
        Application app(argv.m_argc, argv.m_ptrs.data());
        if (app.status() != Application::StartingUp)
        {
            std::fprintf(stderr,
                         "FAIL [forwardedLaunchShowConsoleOnError]: status=%d\n",
                         static_cast<int>(app.status()));
            QDir::setCurrent(saved_cwd);
            return false;
        }
        QMetaObject::invokeMethod(&app, &Application::start,
                                  Qt::QueuedConnection);
        ConsoleOnErrorPeerDriver driver(&app, app_id, msg.serialize());
        driver.start();
        app.exec();
        status = driver.status();
        raw_reply = driver.reply();
        saw_console = driver.sawInstanceWindow();
    }
    QDir::setCurrent(saved_cwd);

    ApplicationMessageReply parsed;
    if (status != LocalPeerRequestStatus::Ok || !parsed.parse(raw_reply) ||
        !parsed.ok || parsed.exit_code != 0 || !saw_console)
    {
        std::fprintf(stderr,
                     "FAIL [forwardedLaunchShowConsoleOnError]: status=%d "
                     "ok=%d code=%d saw_console=%d reply=%s\n",
                     static_cast<int>(status), parsed.ok ? 1 : 0,
                     parsed.exit_code, saw_console ? 1 : 0,
                     raw_reply.constData());
        return false;
    }

    std::fprintf(stderr, "PASS [forwardedLaunchRespectsGuiWindowSettings]\n");
    return true;
}
#endif

struct PeerCheckCase
{
    const char* m_label = nullptr;
    QByteArray m_payload;
    bool m_expect_ok = false;
    Cli::ExitCode m_expect_code = Cli::ExitCode::GeneralFailure;
};

class PeerSequenceThread : public QThread
{
public:
    PeerSequenceThread(const ApplicationId& app_id,
                       QList<PeerCheckCase> cases)
        : m_app_id(app_id), m_cases(std::move(cases))
    {
    }

    bool passed() const noexcept
    {
        return m_passed;
    }

    const QString& failureMessage() const noexcept
    {
        return m_failure;
    }

protected:
    void run() override
    {
        LocalPeer sender(nullptr, m_app_id);
        for (const PeerCheckCase& tc : std::as_const(m_cases))
        {
            QByteArray raw_reply;
            const auto status =
                sender.sendRequestToExisting(tc.m_payload, raw_reply, 2000);
            ApplicationMessageReply parsed;
            if (status != LocalPeerRequestStatus::Ok ||
                !parsed.parse(raw_reply) || parsed.ok != tc.m_expect_ok ||
                parsed.exit_code != Cli::toInt(tc.m_expect_code))
            {
                m_failure = u"%1: status=%2 ok=%3 (expected %4) code=%5 "
                            "(expected %6) reply=%7"_s.arg(
                                QString::fromLatin1(tc.m_label),
                                QString::number(static_cast<int>(status)),
                                QString::number(parsed.ok ? 1 : 0),
                                QString::number(tc.m_expect_ok ? 1 : 0),
                                QString::number(parsed.exit_code),
                                QString::number(Cli::toInt(tc.m_expect_code)),
                                QString::fromUtf8(raw_reply));
                m_passed = false;
                return;
            }
        }
        m_passed = true;
    }

private:
    ApplicationId m_app_id;
    QList<PeerCheckCase> m_cases;
    bool m_passed = false;
    QString m_failure;
};

class PeerSequenceDriver : public QObject
{
    Q_OBJECT

public:
    PeerSequenceDriver(Application* app, const ApplicationId& app_id,
                       QList<PeerCheckCase> cases, bool close_dialogs)
        : QObject(app),
          m_app(app),
          m_worker(app_id, std::move(cases)),
          m_close_dialogs(close_dialogs)
    {
    }

    void start()
    {
        QTimer::singleShot(40, this, &PeerSequenceDriver::launchWorker);
    }

    bool passed() const noexcept
    {
        return m_worker.passed();
    }

    const QString& failureMessage() const noexcept
    {
        return m_worker.failureMessage();
    }

private Q_SLOTS:
    void launchWorker()
    {
        m_worker.start();
        QTimer::singleShot(30, this, &PeerSequenceDriver::poll);
    }

    void poll()
    {
        if (!m_worker.isFinished())
        {
            QTimer::singleShot(30, this, &PeerSequenceDriver::poll);
            return;
        }
        m_worker.wait();
        if (m_close_dialogs)
        {
            const auto widgets = QApplication::topLevelWidgets();
            for (QWidget* widget : widgets)
            {
                if (auto* dlg = qobject_cast<QDialog*>(widget))
                {
                    dlg->done(QDialog::Rejected);
                }
            }
        }
        QTimer::singleShot(50, this, &PeerSequenceDriver::finishQuit);
    }

    void finishQuit()
    {
        m_app->closeAllWindows();
        QCoreApplication::exit(0);
    }

private:
    Application* m_app = nullptr;
    PeerSequenceThread m_worker;
    bool m_close_dialogs = false;
};

#ifndef Q_OS_WIN
class PeerLifecycleThread : public QThread
{
public:
    PeerLifecycleThread(const ApplicationId& app_id, QString pid_file)
        : m_app_id(app_id), m_pid_file(std::move(pid_file))
    {
    }

    bool passed() const noexcept
    {
        return m_passed;
    }

    const QString& failureMessage() const noexcept
    {
        return m_failure;
    }

    qint64 observedPid() const noexcept
    {
        return m_pid;
    }

    bool sendExpect(LocalPeer& sender, const char* label,
                    const ApplicationMessage& msg, bool expect_ok,
                    Cli::ExitCode expect_code)
    {
        QByteArray raw_reply;
        const auto status =
            sender.sendRequestToExisting(msg.serialize(), raw_reply, 2000);
        ApplicationMessageReply parsed;
        if (status != LocalPeerRequestStatus::Ok || !parsed.parse(raw_reply) ||
            parsed.ok != expect_ok ||
            parsed.exit_code != Cli::toInt(expect_code))
        {
            m_failure = u"%1: status=%2 ok=%3 code=%4 reply=%5"_s.arg(
                QString::fromLatin1(label),
                QString::number(static_cast<int>(status)),
                QString::number(parsed.ok ? 1 : 0),
                QString::number(parsed.exit_code), QString::fromUtf8(raw_reply));
            return false;
        }
        return true;
    }

protected:
    void run() override
    {
        LocalPeer sender(nullptr, m_app_id);

        ApplicationMessage launch_msg;
        launch_msg.command = u"launch"_s;
        launch_msg.args.insert(u"id"_s, u"fake-mc"_s);
        launch_msg.args.insert(u"mode"_s, u"offline"_s);
        launch_msg.args.insert(u"noninteractive"_s, u"true"_s);
        if (!sendExpect(sender, "launch start", launch_msg, true,
                        Cli::ExitCode::Success))
        {
            return;
        }

        // Wait until the fake game writes its PID file.
        QElapsedTimer wait_timer;
        wait_timer.start();
        while (wait_timer.elapsed() < 5000 && m_pid <= 0)
        {
            QFile file(m_pid_file);
            if (file.open(QIODevice::ReadOnly))
            {
                bool ok = false;
                const qint64 pid =
                    QString::fromUtf8(file.readAll()).trimmed().toLongLong(&ok);
                if (ok && pid > 0)
                {
                    m_pid = pid;
                    break;
                }
            }
            QThread::msleep(25);
        }
        if (m_pid <= 0)
        {
            m_failure = u"fake game never wrote pid file"_s;
            return;
        }

        if (!sendExpect(sender, "launch while running", launch_msg, false,
                        Cli::ExitCode::AlreadyRunning))
        {
            return;
        }

        ApplicationMessage resume_msg;
        resume_msg.command = u"resume"_s;
        resume_msg.args.insert(u"id"_s, u"fake-mc"_s);
        if (!sendExpect(sender, "resume before pause", resume_msg, false,
                        Cli::ExitCode::GeneralFailure))
        {
            return;
        }

        ApplicationMessage pause_msg;
        pause_msg.command = u"pause"_s;
        pause_msg.args.insert(u"id"_s, u"fake-mc"_s);
        if (!sendExpect(sender, "pause running", pause_msg, true,
                        Cli::ExitCode::Success))
        {
            return;
        }
        if (!sendExpect(sender, "pause already paused", pause_msg, false,
                        Cli::ExitCode::GeneralFailure))
        {
            return;
        }
        if (!sendExpect(sender, "resume paused", resume_msg, true,
                        Cli::ExitCode::Success))
        {
            return;
        }

        ApplicationMessage kill_msg;
        kill_msg.command = u"kill"_s;
        kill_msg.args.insert(u"id"_s, u"fake-mc"_s);
        if (!sendExpect(sender, "kill running", kill_msg, true,
                        Cli::ExitCode::Success))
        {
            return;
        }

        // Wait briefly for the process exit signal to update instance state.
        QElapsedTimer stop_timer;
        stop_timer.start();
        bool saw_stopped = false;
        while (stop_timer.elapsed() < 3000)
        {
            QByteArray raw_reply;
            const auto status = sender.sendRequestToExisting(
                kill_msg.serialize(), raw_reply, 2000);
            ApplicationMessageReply parsed;
            if (status == LocalPeerRequestStatus::Ok &&
                parsed.parse(raw_reply) && !parsed.ok &&
                parsed.exit_code == Cli::toInt(Cli::ExitCode::GeneralFailure))
            {
                saw_stopped = true;
                break;
            }
            QThread::msleep(25);
        }
        if (!saw_stopped)
        {
            m_failure = u"kill after stop did not report not running"_s;
            return;
        }
        m_passed = true;
    }

private:
    ApplicationId m_app_id;
    QString m_pid_file;
    qint64 m_pid = -1;
    bool m_passed = false;
    QString m_failure;
};

class PeerLifecycleDriver : public QObject
{
    Q_OBJECT

public:
    PeerLifecycleDriver(Application* app, const ApplicationId& app_id,
                        QString pid_file)
        : QObject(app), m_app(app), m_worker(app_id, std::move(pid_file))
    {
    }

    void start()
    {
        QTimer::singleShot(40, this, &PeerLifecycleDriver::launchWorker);
    }

    bool passed() const noexcept
    {
        return m_worker.passed();
    }

    const QString& failureMessage() const noexcept
    {
        return m_worker.failureMessage();
    }

    qint64 observedPid() const noexcept
    {
        return m_worker.observedPid();
    }

private Q_SLOTS:
    void launchWorker()
    {
        m_worker.start();
        QTimer::singleShot(30, this, &PeerLifecycleDriver::poll);
    }

    void poll()
    {
        if (!m_worker.isFinished())
        {
            QTimer::singleShot(30, this, &PeerLifecycleDriver::poll);
            return;
        }
        m_worker.wait();
        m_app->closeAllWindows();
        QCoreApplication::exit(0);
    }

private:
    Application* m_app = nullptr;
    PeerLifecycleThread m_worker;
};
#endif

QByteArray serializePeerMessage(const QString& cmd,
                                const QMap<QString, QString>& args)
{
    ApplicationMessage m;
    m.command = cmd;
    m.args = args;
    return m.serialize();
}

bool test_realPeerMessageHandlers()
{
    const QString saved_cwd = QDir::currentPath();

    // 1) During SetupWizard (StartingUp): noninteractive launch and kill fail
    // with AlreadyRunning (7), while interactive launch queues cleanly (0).
    {
        QTemporaryDir tmp(QDir::currentPath() + u"/cliapp-peerwiz-XXXXXX"_s);
        if (!tmp.isValid() ||
            !writeFileWithPastMtime(
                tmp.path() + u"/polymc.cfg"_s,
                QByteArray("[General]\n"
                           "FlameKeyShouldBeFetchedOnStartup=false\n")))
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ApplicationMessage ni_launch;
        ni_launch.command = u"launch"_s;
        ni_launch.args.insert(u"id"_s, u"fake-mc"_s);
        ni_launch.args.insert(u"noninteractive"_s, u"true"_s);

        ApplicationMessage kill_during_wiz;
        kill_during_wiz.command = u"kill"_s;
        kill_during_wiz.args.insert(u"id"_s, u"fake-mc"_s);

        ApplicationMessage queued_launch;
        queued_launch.command = u"launch"_s;
        queued_launch.args.insert(u"id"_s, u"missing-after-wizard"_s);

        const QList<PeerCheckCase> cases = {
            {"unknown command during startup",
             serializePeerMessage(u"bogus"_s, {}), false,
             Cli::ExitCode::UsageError},
            {"activate extra arg during startup",
             serializePeerMessage(u"activate"_s, {{u"extra"_s, u"1"_s}}), false,
             Cli::ExitCode::UsageError},
            {"import missing path during startup",
             serializePeerMessage(u"import"_s, {}), false,
             Cli::ExitCode::UsageError},
            {"launch bad mode during startup",
             serializePeerMessage(
                 u"launch"_s,
                 {{u"id"_s, u"fake-mc"_s}, {u"mode"_s, u"spectator"_s}}),
             false, Cli::ExitCode::UsageError},
            {"noninteractive launch during startup", ni_launch.serialize(),
             false, Cli::ExitCode::AlreadyRunning},
            {"kill during startup", kill_during_wiz.serialize(), false,
             Cli::ExitCode::AlreadyRunning},
            {"interactive launch queued during startup",
             queued_launch.serialize(), true, Cli::ExitCode::Success},
        };

        bool ok = false;
        QString err;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                std::fprintf(stderr,
                             "FAIL [realPeerHandlers/startup]: expected "
                             "StartingUp, got %d\n",
                             static_cast<int>(app.status()));
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            PeerSequenceDriver driver(&app, app_id, cases, true);
            driver.start();
            app.exec();
            ok = driver.passed();
            err = driver.failureMessage();
        }
        QDir::setCurrent(saved_cwd);
        if (!ok)
        {
            std::fprintf(stderr, "FAIL [realPeerHandlers/startup]: %s\n",
                         qPrintable(err));
            return false;
        }
    }

    // 2) Initialized GUI peer: exercise error paths across handlePeerMessage,
    // handlePeerLaunch, handlePeerKill, handlePeerPause, and handlePeerResume.
    QTemporaryDir tmp(QDir::currentPath() + u"/cliapp-peer-XXXXXX"_s);
    if (!tmp.isValid())
    {
        return false;
    }
    const QString fake_java = tmp.path() + u"/fake-java.sh"_s;
    const QString pid_file = tmp.path() + u"/game.pid"_s;
    const QByteArray script =
        u"#!/bin/sh\n"
                "for arg in \"$@\"; do\n"
                "  case \"$arg\" in\n"
                "    *JavaCheck.jar)\n"
                "      echo os.arch=amd64\n"
                "      echo java.version=21.0.1\n"
                "      echo java.vendor=FakeVendor\n"
                "      exit 0\n"
                "      ;;\n"
                "  esac\n"
                "done\n"
                "echo $$ > \"%1\"\n"
                "exec sleep 30\n"_s
            .arg(pid_file)
            .toUtf8();
    if (!writeFileWithPastMtime(fake_java, script) ||
        !QFile::setPermissions(
            fake_java, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                           QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                           QFileDevice::ExeGroup) ||
        !writeFileWithPastMtime(
            tmp.path() + u"/polymc.cfg"_s,
            QByteArray("[General]\n"
                       "Language=en_US\n"
                       "AutomaticJava=true\n"
                       "FlameKeyShouldBeFetchedOnStartup=false\n"
                       "ShowConsole=false\n"
                       "ShowConsoleOnError=false\n")) ||
        !writeFakeOfflineAccount(tmp.path()) ||
        !writeFakeLaunchInstance(tmp.path(), u"fake-mc"_s, u"Fake MC"_s,
                                 fake_java))
    {
        return false;
    }

    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    const QList<PeerCheckCase> error_cases = {
        {"malformed json", QByteArray("{not-json"), false,
         Cli::ExitCode::UsageError},
        {"unknown command", serializePeerMessage(u"bogus"_s, {}), false,
         Cli::ExitCode::UsageError},
        {"activate extra arg",
         serializePeerMessage(u"activate"_s, {{u"extra"_s, u"1"_s}}), false,
         Cli::ExitCode::UsageError},
        {"import empty path", serializePeerMessage(u"import"_s, {}), false,
         Cli::ExitCode::UsageError},
        {"launch extra arg",
         serializePeerMessage(u"launch"_s,
                              {{u"id"_s, u"fake-mc"_s}, {u"bogus"_s, u"1"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch missing id", serializePeerMessage(u"launch"_s, {}), false,
         Cli::ExitCode::UsageError},
        {"launch unknown instance",
         serializePeerMessage(u"launch"_s, {{u"id"_s, u"nope"_s}}), false,
         Cli::ExitCode::NotFound},
        {"launch bad mode",
         serializePeerMessage(
             u"launch"_s,
             {{u"id"_s, u"fake-mc"_s}, {u"mode"_s, u"spectator"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch offlineName in online mode",
         serializePeerMessage(
             u"launch"_s,
             {{u"id"_s, u"fake-mc"_s}, {u"offlineName"_s, u"Steve"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch offlineName without noninteractive",
         serializePeerMessage(u"launch"_s,
                              {{u"id"_s, u"fake-mc"_s},
                               {u"mode"_s, u"offline"_s},
                               {u"offlineName"_s, u"Steve"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch offlineName with noninteractive=false",
         serializePeerMessage(u"launch"_s,
                              {{u"id"_s, u"fake-mc"_s},
                               {u"mode"_s, u"offline"_s},
                               {u"offlineName"_s, u"Steve"_s},
                               {u"noninteractive"_s, u"false"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch empty offlineName in online mode",
         serializePeerMessage(
             u"launch"_s,
             {{u"id"_s, u"fake-mc"_s}, {u"offlineName"_s, u""_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch empty offlineName without noninteractive",
         serializePeerMessage(u"launch"_s,
                              {{u"id"_s, u"fake-mc"_s},
                               {u"mode"_s, u"offline"_s},
                               {u"offlineName"_s, u""_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch empty offlineName with noninteractive",
         serializePeerMessage(u"launch"_s,
                              {{u"id"_s, u"fake-mc"_s},
                               {u"mode"_s, u"offline"_s},
                               {u"offlineName"_s, u""_s},
                               {u"noninteractive"_s, u"true"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch bad noninteractive",
         serializePeerMessage(
             u"launch"_s,
             {{u"id"_s, u"fake-mc"_s}, {u"noninteractive"_s, u"maybe"_s}}),
         false, Cli::ExitCode::UsageError},
        {"launch bad server",
         serializePeerMessage(
             u"launch"_s,
             {{u"id"_s, u"fake-mc"_s}, {u"server"_s, u"example.com:0"_s}}),
         false, Cli::ExitCode::UsageError},
        {"kill missing id", serializePeerMessage(u"kill"_s, {}), false,
         Cli::ExitCode::UsageError},
        {"kill extra arg",
         serializePeerMessage(u"kill"_s,
                              {{u"id"_s, u"fake-mc"_s}, {u"extra"_s, u"1"_s}}),
         false, Cli::ExitCode::UsageError},
        {"kill unknown instance",
         serializePeerMessage(u"kill"_s, {{u"id"_s, u"nope"_s}}), false,
         Cli::ExitCode::NotFound},
        {"kill not running",
         serializePeerMessage(u"kill"_s, {{u"id"_s, u"fake-mc"_s}}), false,
         Cli::ExitCode::GeneralFailure},
        {"pause extra arg",
         serializePeerMessage(u"pause"_s,
                              {{u"id"_s, u"fake-mc"_s}, {u"extra"_s, u"1"_s}}),
         false, Cli::ExitCode::UsageError},
        {"pause unknown instance",
         serializePeerMessage(u"pause"_s, {{u"id"_s, u"nope"_s}}), false,
         Cli::ExitCode::NotFound},
        {"pause not running",
         serializePeerMessage(u"pause"_s, {{u"id"_s, u"fake-mc"_s}}), false,
         Cli::ExitCode::GeneralFailure},
        {"resume extra arg",
         serializePeerMessage(u"resume"_s,
                              {{u"id"_s, u"fake-mc"_s}, {u"extra"_s, u"1"_s}}),
         false, Cli::ExitCode::UsageError},
        {"resume unknown instance",
         serializePeerMessage(u"resume"_s, {{u"id"_s, u"nope"_s}}), false,
         Cli::ExitCode::NotFound},
        {"resume not running",
         serializePeerMessage(u"resume"_s, {{u"id"_s, u"fake-mc"_s}}), false,
         Cli::ExitCode::GeneralFailure},
    };

    {
        bool ok = false;
        QString err;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                std::fprintf(stderr,
                             "FAIL [realPeerHandlers/errors]: expected "
                             "StartingUp, got %d\n",
                             static_cast<int>(app.status()));
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            PeerSequenceDriver driver(&app, app_id, error_cases, false);
            driver.start();
            app.exec();
            ok = driver.passed();
            err = driver.failureMessage();
        }
        QDir::setCurrent(saved_cwd);
        if (!ok)
        {
            std::fprintf(stderr, "FAIL [realPeerHandlers/errors]: %s\n",
                         qPrintable(err));
            return false;
        }
    }

#ifndef Q_OS_WIN
    // 3) Full running lifecycle through the real handlers: launch -> reject
    // duplicate launch -> reject resume -> pause -> reject second pause ->
    // resume -> kill -> reject second kill.
    {
        QFile::remove(pid_file);
        bool ok = false;
        QString err;
        qint64 pid = -1;
        {
            ArgvBuilder argv({u"polymc"_s, u"-d"_s, tmp.path()});
            Application app(argv.m_argc, argv.m_ptrs.data());
            if (app.status() != Application::StartingUp)
            {
                std::fprintf(stderr,
                             "FAIL [realPeerHandlers/lifecycle]: status=%d\n",
                             static_cast<int>(app.status()));
                QDir::setCurrent(saved_cwd);
                return false;
            }
            QMetaObject::invokeMethod(&app, &Application::start,
                                      Qt::QueuedConnection);
            PeerLifecycleDriver driver(&app, app_id, pid_file);
            driver.start();
            app.exec();
            ok = driver.passed();
            err = driver.failureMessage();
            pid = driver.observedPid();
        }
        QDir::setCurrent(saved_cwd);
        if (pid > 0 && ::kill(static_cast<pid_t>(pid), 0) == 0)
        {
            ::kill(static_cast<pid_t>(pid), SIGKILL);
        }
        if (!ok)
        {
            std::fprintf(stderr, "FAIL [realPeerHandlers/lifecycle]: %s\n",
                         qPrintable(err));
            return false;
        }
    }
#endif

    std::fprintf(stderr, "PASS [realPeerMessageHandlers]\n");
    return true;
}

#ifndef Q_OS_WIN
bool test_launchStartDistinguishesCrashFromNormalExit()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString exit_java = tmp.path() + u"/fake-java-exit11.sh"_s;
    const QString crash_java = tmp.path() + u"/fake-java-segv.sh"_s;
    const auto perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                       QFileDevice::ExeOwner | QFileDevice::ReadGroup |
                       QFileDevice::ExeGroup;
    const QByteArray exit_script(
        "#!/bin/sh\n"
        "for arg in \"$@\"; do\n"
        "  case \"$arg\" in\n"
        "    *JavaCheck.jar)\n"
        "      echo os.arch=amd64\n"
        "      echo java.version=21.0.1\n"
        "      echo java.vendor=FakeVendor\n"
        "      exit 0\n"
        "      ;;\n"
        "  esac\n"
        "done\n"
        "exit 11\n");
    const QByteArray crash_script(
        "#!/bin/sh\n"
        "for arg in \"$@\"; do\n"
        "  case \"$arg\" in\n"
        "    *JavaCheck.jar)\n"
        "      echo os.arch=amd64\n"
        "      echo java.version=21.0.1\n"
        "      echo java.vendor=FakeVendor\n"
        "      exit 0\n"
        "      ;;\n"
        "  esac\n"
        "done\n"
        "ulimit -c 0 2>/dev/null || true\n"
        "kill -SEGV $$\n");
    if (!writeFileWithPastMtime(exit_java, exit_script) ||
        !QFile::setPermissions(exit_java, perms) ||
        !writeFileWithPastMtime(crash_java, crash_script) ||
        !QFile::setPermissions(crash_java, perms) ||
        !writeFakeOfflineAccount(tmp.path()) ||
        !writeFakeLaunchInstance(tmp.path(), u"exit11"_s, u"Exit 11"_s,
                                 exit_java) ||
        !writeFakeLaunchInstance(tmp.path(), u"crash11"_s, u"Crash 11"_s,
                                 crash_java))
    {
        return false;
    }

    // 1) Normal non-zero exit 11: crashed=false, message says exited.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"start"_s, u"exit11"_s, u"--offline"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) ||
            err.error != QJsonParseError::NoError ||
            details.value("gameExitCode"_L1).toInt(-1) != 11 ||
            !details.contains("crashed"_L1) ||
            details.value("crashed"_L1).toBool() ||
            !err_obj.value("message"_L1)
                 .toString()
                 .contains("exited with code 11"_L1))
        {
            std::fprintf(stderr, "FAIL [launchStartExit11]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    // 2) Signal crash (SIGSEGV): crashed=true, aborted=false, message says
    // crashed.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"start"_s, u"crash11"_s, u"--offline"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(out, &err);
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        const QJsonObject details = err_obj.value("details"_L1).toObject();
        if (rc != Cli::toInt(Cli::ExitCode::LaunchFailure) ||
            err.error != QJsonParseError::NoError ||
            details.value("gameExitCode"_L1).toInt(-1) != 11 ||
            !details.value("crashed"_L1).toBool() ||
            details.value("aborted"_L1).toBool() ||
            !err_obj.value("message"_L1).toString().contains("crashed"_L1))
        {
            std::fprintf(stderr, "FAIL [launchStartCrash11]: rc=%d out=%s\n",
                         rc, out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [launchStartDistinguishesCrashFromNormalExit]\n");
    return true;
}
#endif

bool test_launchPeerTimeoutAndPeerClosedMessages()
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !populateSampleDataDir(tmp.path()))
    {
        return false;
    }
    const QString canonical = QDir(tmp.path()).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);

    // 1) Slow peer (TimedOut) for launch start and launch pause -> exit 1 with
    // #1898's message warning that the request may still be carried out.
    {
        PausedPeerServerThread slow_peer(app_id);
        slow_peer.start();
        if (!slow_peer.waitUntilListening())
        {
            slow_peer.stop();
            return false;
        }

        const QList<QStringList> cmds = {
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"start"_s, u"demo"_s, u"--offline"_s},
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"pause"_s, u"demo"_s},
        };
        for (const QStringList& cmd : cmds)
        {
            StdoutCapture capture;
            const int rc = runApp(cmd, nullptr);
            const QByteArray out = capture.readAll();
            const QJsonObject err_obj =
                QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
            const QString msg = err_obj.value("message"_L1).toString();
            if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
                err_obj.value("code"_L1).toString() != "general-failure"_L1 ||
                msg != u"PolyMC did not answer in time; the request may still "
                       "be carried out."_s)
            {
                slow_peer.drainMessagesAndStop();
                std::fprintf(stderr,
                             "FAIL [launchPeerTimedOut]: rc=%d out=%s\n", rc,
                             out.constData());
                return false;
            }
        }
        slow_peer.drainMessagesAndStop();
    }

    // 2) Dying peer (PeerClosed) for launch start -> exit 1 with #1898's
    // message warning that the request may or may not have been carried out.
    {
        DyingPeerServerThread dying_peer(app_id, 250);
        dying_peer.start();
        if (!dying_peer.waitUntilListening())
        {
            dying_peer.wait();
            return false;
        }

        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--json"_s, u"launch"_s,
             u"start"_s, u"demo"_s, u"--offline"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        dying_peer.wait();

        const QJsonObject err_obj =
            QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
        const QString msg = err_obj.value("message"_L1).toString();
        if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
            err_obj.value("code"_L1).toString() != "general-failure"_L1 ||
            msg != u"PolyMC closed the connection without answering; the "
                   "request may or may not have been carried out."_s)
        {
            std::fprintf(stderr, "FAIL [launchPeerClosed]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [launchPeerTimeoutAndPeerClosedMessages]\n");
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
    if (!test_peerInteractiveLaunchAndImportReplyBeforeDialog())
    {
        ++failures;
    }
    if (!test_launchStartInterruptAndNameLookup())
    {
        ++failures;
    }
#ifndef Q_OS_WIN
    if (!test_forwardedLaunchRespectsGuiWindowSettings())
    {
        ++failures;
    }
#endif
    if (!test_realPeerMessageHandlers())
    {
        ++failures;
    }
#ifndef Q_OS_WIN
    if (!test_launchStartDistinguishesCrashFromNormalExit())
    {
        ++failures;
    }
#endif
    if (!test_launchPeerTimeoutAndPeerClosedMessages())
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
