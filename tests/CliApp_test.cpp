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

#include <LocalPeer.h>

#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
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
        m_sent = peer.sendMessageToExisting(m_payload, m_timeout_ms);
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
                     "(before=%lld entries, after=%lld entries)\n",
                     static_cast<long long>(before.size()),
                     static_cast<long long>(after.size()));
        for (const auto& entry : after)
        {
            std::fprintf(stderr, "  after: %s (dir=%d mtime=%lld len=%lld)\n",
                         qPrintable(entry.m_rel_path), entry.m_is_dir ? 1 : 0,
                         static_cast<long long>(entry.m_mtime_ms),
                         static_cast<long long>(entry.m_content.size()));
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
                     "(len=%lld): %s\n",
                     static_cast<long long>(out.size()), out.constData());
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
                     "for demo, got %lld\n",
                     static_cast<long long>(msgs.size()));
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

}  // namespace

int main(int /*argc*/, char** /*argv*/)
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
    return failures == 0 ? 0 : 1;
}

#include "CliApp_test.moc"
