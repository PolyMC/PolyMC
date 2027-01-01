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
#include "ArchiveReader.h"
#include "BuildConfig.h"
#include "FileSystem.h"
#include "InstanceImportTask.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/auth/AccountList.h"
#include "modplatform/flame/FlameInstanceCreationTask.h"
#include "modplatform/helpers/ModpackInstallPolicy.h"
#include "modplatform/modrinth/ModrinthInstanceCreationTask.h"
#include "modplatform/technic/SolderPackInstallTask.h"
#include "settings/SettingsObject.h"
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
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWaitCondition>
#include <QWidget>

#ifndef QT_NO_SSL
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#endif

#include <algorithm>
#include <atomic>
#include <csignal>
#include <cstdio>
#include <memory>
#include <vector>

#ifdef Q_OS_WIN
#include <io.h>
#include <string>
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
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

    // 1b) Slow/unresponsive listening GUI socket with --import still queues
    // the "import" message on the peer and returns GeneralFailure (exit 1) on
    // timeout (per CLI forwarding semantics).
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString fake_pack = FS::pathCombine(tmp.path(), u"fake-pack.zip"_s);
        if (!FS::write(fake_pack, "zip"))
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
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s, fake_pack},
            nullptr);
        const QList<QByteArray> msgs = slow_peer.drainMessagesAndStop();

        bool saw_import = false;
        for (const QByteArray& raw : msgs)
        {
            if (raw.contains("import") && raw.contains("fake-pack.zip"))
            {
                saw_import = true;
            }
        }
        if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) || !saw_import)
        {
            std::fprintf(stderr,
                         "FAIL [doubleStartSlowPeerImport]: rc=%d msgs=%zu "
                         "import=%d\n",
                         rc, static_cast<size_t>(msgs.size()),
                         saw_import ? 1 : 0);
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
    ImportDropPeerThread(const ApplicationId& app_id, int drop_count)
        : m_app_id(app_id), m_drop_count(drop_count)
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

        int dropped = 0;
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

                if (dropped < m_drop_count)
                {
                    ++dropped;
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
    int m_drop_count = 0;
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

    // 1) GUI double-start ("activate"): peer closes first connection without
    // ACK while lock remains held, then ACKs retried "activate" -> exit 0.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, 1);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp({u"polymc"_s, u"-d"_s, tmp.path()}, nullptr);
        peer.stop();

        const QList<QByteArray> received = peer.receivedMessages();
        const QList<QByteArray> acked = peer.ackedMessages();
        int activate_sent = 0;
        int activate_acked = 0;
        for (const QByteArray& raw : received)
        {
            if (raw.contains("activate"))
            {
                ++activate_sent;
            }
        }
        for (const QByteArray& raw : acked)
        {
            if (raw.contains("activate"))
            {
                ++activate_acked;
            }
        }
        if (rc != 0 || activate_sent != 2 || activate_acked != 1)
        {
            std::fprintf(stderr,
                         "FAIL [activateRetryOnPeerClosed]: rc=%d "
                         "activate_sent=%d activate_acked=%d\n",
                         rc, activate_sent, activate_acked);
            ok = false;
        }
    }

    // 2) GUI double-start ("activate"): peer closes EVERY connection while
    // lock remains held -> must fail with exit 7 (AlreadyRunning), NOT exit 0.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, 10);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp({u"polymc"_s, u"-d"_s, tmp.path()}, nullptr);
        peer.stop();

        if (rc != Cli::toInt(Cli::ExitCode::AlreadyRunning) ||
            peer.receivedMessages().isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [activateAlwaysDroppedExits7]: rc=%d "
                         "received=%zu\n",
                         rc,
                         static_cast<size_t>(
                             peer.receivedMessages().size()));
            ok = false;
        }
    }

    // 3) Legacy --import with existing pack when peer closes connection
    // without ACK -> sends "import" once (no retry/duplicate, no "activate")
    // and returns GeneralFailure (exit 1) per CLI forwarding semantics.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString fake_pack =
            FS::pathCombine(tmp.path(), u"closed-peer-pack.zip"_s);
        if (!FS::write(fake_pack, "zip"))
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, 1);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s, fake_pack},
            nullptr);
        peer.stop();

        const QList<QByteArray> received = peer.receivedMessages();
        const bool saw_import =
            received.size() == 1 && received.first().contains("import") &&
            received.first().contains("closed-peer-pack.zip");
        if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) || !saw_import)
        {
            std::fprintf(stderr,
                         "FAIL [legacyImportPeerClosedExits1]: rc=%d "
                         "received=%zu\n",
                         rc, static_cast<size_t>(received.size()));
            ok = false;
        }
    }

    // 4) Legacy --import with missing file fails validation before contacting
    // peer -> exit 3 (NotFound), zero peer messages.
    {
        QTemporaryDir tmp;
        if (!tmp.isValid())
        {
            return false;
        }
        const QString canonical = QDir(tmp.path()).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);

        ImportDropPeerThread peer(app_id, 0);
        peer.start();
        if (!peer.waitUntilListening())
        {
            peer.stop();
            return false;
        }

        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, tmp.path(), u"--import"_s,
             FS::pathCombine(tmp.path(), u"missing-pack.zip"_s)},
            nullptr);
        peer.stop();

        if (rc != Cli::toInt(Cli::ExitCode::NotFound) ||
            !peer.receivedMessages().isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [legacyImportMissingNotForwarded]: rc=%d "
                         "received=%zu\n",
                         rc,
                         static_cast<size_t>(
                             peer.receivedMessages().size()));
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

bool createZipWithEntries(const QString& path,
                          const QVector<QPair<QString, QByteArray>>& entries)
{
    QTemporaryDir staging;
    if (!staging.isValid())
    {
        return false;
    }

    Archive::ZipWriter writer;
    if (!writer.open(path))
    {
        return false;
    }

    for (const auto& entry : entries)
    {
        const QString disk_path = FS::pathCombine(staging.path(), entry.first);
        if (!FS::write(disk_path, entry.second))
        {
            return false;
        }
        if (!writer.addDiskFile(QFileInfo(disk_path), entry.first))
        {
            return false;
        }
    }

    return static_cast<bool>(writer.close());
}

class TrapHttpProxyHandler : public QObject
{
    Q_OBJECT

public:
    TrapHttpProxyHandler(QTcpServer* server, QMutex* mutex,
                         QStringList* requests, QObject* parent = nullptr)
        : QObject(parent),
          m_server(server),
          m_mutex(mutex),
          m_requests(requests)
    {
        connect(m_server, &QTcpServer::newConnection, this,
                &TrapHttpProxyHandler::onNewConnection);
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* sock = m_server->nextPendingConnection())
        {
            connect(sock, &QTcpSocket::readyRead, this,
                    &TrapHttpProxyHandler::onSocketReadyRead);
            connect(sock, &QTcpSocket::disconnected, sock,
                    &QObject::deleteLater);
        }
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QTcpSocket*>(sender());
        if (!sock)
        {
            return;
        }
        const QByteArray data = sock->readAll();
        if (data.isEmpty())
        {
            return;
        }
        const qsizetype eol = data.indexOf('\n');
        const QString first_line =
            QString::fromUtf8(eol >= 0 ? data.left(eol) : data).trimmed();
        {
            QMutexLocker locker(m_mutex);
            m_requests->append(first_line);
        }
        sock->write(
            "HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\n"
            "Connection: close\r\n\r\n");
        sock->flush();
        sock->disconnectFromHost();
    }

private:
    QTcpServer* m_server = nullptr;
    QMutex* m_mutex = nullptr;
    QStringList* m_requests = nullptr;
};

template <typename ServerThread>
bool startListeningWithPrepApp(ServerThread& server)
{
    int fake_argc = 1;
    char fake_arg0[] = "proxy-prep";
    char* fake_argv[] = {fake_arg0, nullptr};
    // On Windows, QEventDispatcherWin32::registerSocketNotifier() skips
    // WSAAsyncSelect while QCoreApplication::closingDown() is true (which
    // persists after an earlier Application instance is destroyed).
    std::unique_ptr<QCoreApplication> prep_app;
    if (!QCoreApplication::instance())
    {
        prep_app = std::make_unique<QCoreApplication>(fake_argc, fake_argv);
    }
    server.start();
    if (!server.waitUntilListening())
    {
        server.quit();
        server.wait();
        return false;
    }
    return true;
}

class TrapHttpProxyThread : public QThread
{
public:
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
        return m_port != 0;
    }

    quint16 port() const
    {
        QMutexLocker locker(&m_mutex);
        return m_port;
    }

    QStringList takeRequests()
    {
        QMutexLocker locker(&m_mutex);
        QStringList copy = m_requests;
        m_requests.clear();
        return copy;
    }

protected:
    void run() override
    {
        QTcpServer server;
        const bool ok = server.listen(QHostAddress::LocalHost, 0);
        TrapHttpProxyHandler handler(&server, &m_mutex, &m_requests);
        {
            QMutexLocker locker(&m_mutex);
            m_port = ok ? server.serverPort() : 0;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (ok)
        {
            exec();
        }
    }

private:
    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    quint16 m_port = 0;
    QStringList m_requests;
};

bool test_modpackCurseForgeKeyConsent()
{
    if (!BuildConfig.FLAME_API_KEY.isEmpty() ||
        BuildConfig.FLAME_API_KEY_API_URL.isEmpty())
    {
        std::fprintf(stderr, "SKIP [modpackCurseForgeKeyConsent]\n");
        return true;
    }

    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString cf_zip = FS::pathCombine(tmp.path(), u"cf_pack.zip"_s);
    const QByteArray manifest = R"({
        "minecraft": { "version": "1.20.1", "modLoaders": [] },
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "CF Consent Pack",
        "version": "1.0",
        "files": [ { "projectID": 12345, "fileID": 67890, "required": true } ]
    })";
    if (!createZipWithEntries(cf_zip, {{u"manifest.json"_s, manifest}}))
    {
        return false;
    }

    TrapHttpProxyThread proxy;
    if (!startListeningWithPrepApp(proxy))
    {
        return false;
    }

    const QString key_host = QUrl(BuildConfig.FLAME_API_KEY_API_URL).host();
    const QString proxy_cfg =
        u"ProxyType=HTTP\nProxyAddr=127.0.0.1\nProxyPort=%1\n"_s.arg(
            proxy.port());

    // 1) User said "No" in GUI (FlameKeyShouldBeFetchedOnStartup=false), no
    // flag -> exit 8, zero requests, GUI notice shown, setting unchanged.
    {
        const QString d1 = FS::pathCombine(tmp.path(), u"d1"_s);
        const QString cfg_path = FS::pathCombine(d1, u"polymc.cfg"_s);
        if (!writeFileWithPastMtime(
                cfg_path,
                (u"[General]\nFlameKeyShouldBeFetchedOnStartup=false\n"_s +
                 proxy_cfg)
                    .toUtf8()))
        {
            proxy.quit();
            proxy.wait();
            return false;
        }
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, d1, u"--json"_s, u"modpack"_s, u"import"_s,
             cf_zip},
            nullptr);
        const QByteArray out = capture.readAll();
        const QStringList hits = proxy.takeRequests();
        const QJsonObject err_obj =
            QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
        const QByteArray cfg_after =
            FS::read(cfg_path).valueOr(QByteArray());
        if (rc != Cli::toInt(Cli::ExitCode::UserActionNeeded) ||
            !hits.isEmpty() ||
            err_obj.value("details"_L1).toObject().value("kind"_L1).toString() !=
                "curseforge-key-required"_L1 ||
            !err_obj.value("message"_L1).toString().contains(
                "Terms of Service"_L1) ||
            !cfg_after.contains("FlameKeyShouldBeFetchedOnStartup=false") ||
            cfg_after.contains("FlameKeyOverride"))
        {
            std::fprintf(stderr,
                         "FAIL [modpackCurseForgeKeyConsent/import-no-flag]: "
                         "rc=%d hits=%zu out=%s\n",
                         rc, static_cast<size_t>(hits.size()),
                         out.constData());
            proxy.quit();
            proxy.wait();
            return false;
        }
    }

    // 2) GUI choice not yet made (FlameKeyShouldBeFetchedOnStartup=true), no
    // flag -> exit 8, zero requests, GUI choice NOT turned off.
    {
        const QString d2 = FS::pathCombine(tmp.path(), u"d2"_s);
        const QString cfg_path = FS::pathCombine(d2, u"polymc.cfg"_s);
        if (!writeFileWithPastMtime(
                cfg_path,
                (u"[General]\nFlameKeyShouldBeFetchedOnStartup=true\n"_s +
                 proxy_cfg)
                    .toUtf8()))
        {
            proxy.quit();
            proxy.wait();
            return false;
        }
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, d2, u"--json"_s, u"modpack"_s, u"install"_s,
             u"curseforge:1"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QStringList hits = proxy.takeRequests();
        const QByteArray cfg_after =
            FS::read(cfg_path).valueOr(QByteArray());
        if (rc != Cli::toInt(Cli::ExitCode::UserActionNeeded) ||
            !hits.isEmpty() ||
            !cfg_after.contains("FlameKeyShouldBeFetchedOnStartup=true"))
        {
            std::fprintf(stderr,
                         "FAIL [modpackCurseForgeKeyConsent/install-no-flag]: "
                         "rc=%d hits=%zu out=%s\n",
                         rc, static_cast<size_t>(hits.size()),
                         out.constData());
            proxy.quit();
            proxy.wait();
            return false;
        }
    }

    // 3) FTB install without flag must NOT contact the CF key server before
    // fetching the FTB pack manifest.
    {
        const QString d3 = FS::pathCombine(tmp.path(), u"d3"_s);
        const QString cfg_path = FS::pathCombine(d3, u"polymc.cfg"_s);
        if (!writeFileWithPastMtime(
                cfg_path,
                (u"[General]\nFlameKeyShouldBeFetchedOnStartup=false\n"_s +
                 proxy_cfg)
                    .toUtf8()))
        {
            proxy.quit();
            proxy.wait();
            return false;
        }
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, d3, u"--json"_s, u"modpack"_s, u"install"_s,
             u"ftb:18"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QStringList hits = proxy.takeRequests();
        bool hit_key_server = false;
        for (const QString& req : hits)
        {
            if (req.contains(key_host, Qt::CaseInsensitive))
            {
                hit_key_server = true;
            }
        }
        if (rc != Cli::toInt(Cli::ExitCode::NetworkFailure) ||
            hits.isEmpty() || hit_key_server)
        {
            std::fprintf(stderr,
                         "FAIL [modpackCurseForgeKeyConsent/ftb-no-early-fetch]: "
                         "rc=%d hits=%zu key_hit=%d out=%s\n",
                         rc, static_cast<size_t>(hits.size()),
                         hit_key_server ? 1 : 0, out.constData());
            proxy.quit();
            proxy.wait();
            return false;
        }
    }

    // 4) With --fetch-curseforge-key, a failed key fetch reports the fetch
    // error (not "Unable to resolve mod IDs") and leaves saved choice intact.
    {
        const QString d4 = FS::pathCombine(tmp.path(), u"d4"_s);
        const QString cfg_path = FS::pathCombine(d4, u"polymc.cfg"_s);
        if (!writeFileWithPastMtime(
                cfg_path,
                (u"[General]\nFlameKeyShouldBeFetchedOnStartup=true\n"_s +
                 proxy_cfg)
                    .toUtf8()))
        {
            proxy.quit();
            proxy.wait();
            return false;
        }
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, d4, u"--json"_s, u"modpack"_s, u"import"_s,
             cf_zip, u"--fetch-curseforge-key"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QStringList hits = proxy.takeRequests();
        const QJsonObject err_obj =
            QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
        const QByteArray cfg_after =
            FS::read(cfg_path).valueOr(QByteArray());
        if (rc != Cli::toInt(Cli::ExitCode::NetworkFailure) ||
            hits.isEmpty() ||
            !err_obj.value("message"_L1).toString().contains(
                "Failed to fetch CurseForge API key"_L1) ||
            !cfg_after.contains("FlameKeyShouldBeFetchedOnStartup=true"))
        {
            std::fprintf(stderr,
                         "FAIL [modpackCurseForgeKeyConsent/fetch-failed]: "
                         "rc=%d hits=%zu out=%s\n",
                         rc, static_cast<size_t>(hits.size()),
                         out.constData());
            proxy.quit();
            proxy.wait();
            return false;
        }
    }

    proxy.quit();
    proxy.wait();
    std::fprintf(stderr, "PASS [modpackCurseForgeKeyConsent]\n");
    return true;
}

bool test_legacyImportForwardsWhenRunning()
{
    QTemporaryDir tmp;
    if (!tmp.isValid() || !populateSampleDataDir(tmp.path()))
    {
        return false;
    }

    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    if (!QDir().mkpath(pack_dir))
    {
        return false;
    }
    const QString sample_zip = FS::pathCombine(pack_dir, u"sample.zip"_s);
    if (!createZipWithEntries(
            sample_zip,
            {{u"mmc-pack.json"_s,
              R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true}]})"},
             {u"instance.cfg"_s, "InstanceType=OneSix\nname=Sample\n"}}))
    {
        return false;
    }
    const QString expected_url =
        QUrl::fromLocalFile(QFileInfo(sample_zip).canonicalFilePath())
            .toString();

    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    if (!QDir().mkpath(data_dir) || !populateSampleDataDir(data_dir))
    {
        return false;
    }
    const QString canonical = QDir(data_dir).canonicalPath();
    const ApplicationId app_id = ApplicationId::fromPath(canonical);
    const QList<DirEntrySnapshot> before = snapshotDirectory(data_dir);

    PeerServerThread server(app_id);
    server.start();
    if (!server.waitUntilReady())
    {
        server.quit();
        server.wait();
        return false;
    }

    // 1) Legacy -I forwards to running PolyMC with exit 0.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s, sample_zip},
            nullptr);
        const QByteArray out = capture.readAll();
        const QJsonObject obj = QJsonDocument::fromJson(out).object();
        if (rc != 0 || !obj.value("forwarded"_L1).toBool() ||
            obj.value("command"_L1).toString() != "import"_L1)
        {
            std::fprintf(stderr,
                         "FAIL [legacyImportForwards/valid]: rc=%d out=%s\n",
                         rc, out.constData());
            server.quit();
            server.wait();
            return false;
        }
    }

    // 2) Legacy -I with missing file exits 3 without sending a message.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s,
             FS::pathCombine(pack_dir, u"missing.zip"_s)},
            nullptr);
        const QByteArray out = capture.readAll();
        if (rc != Cli::toInt(Cli::ExitCode::NotFound))
        {
            std::fprintf(stderr,
                         "FAIL [legacyImportForwards/missing]: rc=%d out=%s\n",
                         rc, out.constData());
            server.quit();
            server.wait();
            return false;
        }
    }

    // 3) `modpack import` still exits 7 (does not forward).
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"import"_s, sample_zip},
            nullptr);
        const QByteArray out = capture.readAll();
        if (rc != Cli::toInt(Cli::ExitCode::AlreadyRunning))
        {
            std::fprintf(
                stderr,
                "FAIL [legacyImportForwards/modpack-import]: rc=%d out=%s\n",
                rc, out.constData());
            server.quit();
            server.wait();
            return false;
        }
    }

    server.quit();
    server.wait();

    const QList<QByteArray> msgs = server.receivedMessages();
    if (msgs.size() != 1)
    {
        std::fprintf(
            stderr,
            "FAIL [legacyImportForwards/msgs]: expected 1 message, got %zu\n",
            static_cast<size_t>(msgs.size()));
        return false;
    }
    ApplicationMessage parsed_msg;
    if (!parsed_msg.parse(msgs.at(0)) || parsed_msg.command != "import"_L1 ||
        parsed_msg.args.value(u"path"_s) != expected_url)
    {
        std::fprintf(stderr,
                     "FAIL [legacyImportForwards/payload]: cmd=%s path=%s "
                     "expected=%s\n",
                     qPrintable(parsed_msg.command),
                     qPrintable(parsed_msg.args.value(u"path"_s)),
                     qPrintable(expected_url));
        return false;
    }

    const QList<DirEntrySnapshot> after = snapshotDirectory(data_dir);
    if (before != after)
    {
        std::fprintf(stderr,
                     "FAIL [legacyImportForwards]: data dir modified during "
                     "forwarding\n");
        return false;
    }

    std::fprintf(stderr, "PASS [legacyImportForwardsWhenRunning]\n");
    return true;
}

bool setPathMtimeHoursAgo(const QString& path, int hours_ago)
{
    const qint64 target = QDateTime::currentSecsSinceEpoch() -
                          static_cast<qint64>(hours_ago) * 3600;
#ifndef Q_OS_WIN
    struct timespec times[2]{};
    times[0].tv_sec = target;
    times[0].tv_nsec = 0;
    times[1].tv_sec = target;
    times[1].tv_nsec = 0;
    const QByteArray encoded = QFile::encodeName(path);
    return ::utimensat(AT_FDCWD, encoded.constData(), times,
                       AT_SYMLINK_NOFOLLOW) == 0;
#else
    const std::wstring wide = path.toStdWString();
    HANDLE handle = CreateFileW(
        wide.c_str(), FILE_WRITE_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return false;
    }
    ULARGE_INTEGER uli{};
    uli.QuadPart =
        (static_cast<unsigned long long>(target) + 11644473600ULL) *
        10000000ULL;
    FILETIME ft{};
    ft.dwLowDateTime = uli.LowPart;
    ft.dwHighDateTime = uli.HighPart;
    const BOOL ok = SetFileTime(handle, nullptr, &ft, &ft);
    CloseHandle(handle);
    return ok != 0;
#endif
}

bool test_modpackImportCleansStaleStaging()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    const QString outside_dir = FS::pathCombine(tmp.path(), u"outside"_s);
    const QString outside_file = FS::pathCombine(outside_dir, u"keep.txt"_s);
    if (!QDir().mkpath(pack_dir) || !FS::write(outside_file, "precious"))
    {
        return false;
    }

    const QString sample_zip = FS::pathCombine(pack_dir, u"sample.zip"_s);
    if (!createZipWithEntries(
            sample_zip,
            {{u"mmc-pack.json"_s,
              R"({"formatVersion":1,"components":[{"uid":"net.minecraft","version":"1.20.4","important":true}]})"},
             {u"instance.cfg"_s, "InstanceType=OneSix\nname=Sample\n"}}))
    {
        return false;
    }

    // 1) While holding the data folder lock, import cleans stale .LAUNCHER_TEMP
    // entries older than 24h without following symlinks, and leaves fresh
    // entries (and old top folders with fresh nested files) untouched.
    {
        const QString data_dir = FS::pathCombine(tmp.path(), u"data_clean"_s);
        if (!QDir().mkpath(data_dir) || !populateSampleDataDir(data_dir))
        {
            return false;
        }
        const QString temp_root =
            FS::pathCombine(data_dir, u"instances"_s, u".LAUNCHER_TEMP"_s);
        const QString stale_dir = FS::pathCombine(temp_root, u"stale_pack"_s);
        const QString stale_file = FS::pathCombine(stale_dir, u"leftover.txt"_s);
        const QString fresh_dir = FS::pathCombine(temp_root, u"fresh_pack"_s);
        const QString fresh_file = FS::pathCombine(fresh_dir, u"active.txt"_s);
        const QString old_top_fresh_dir =
            FS::pathCombine(temp_root, u"old_top_fresh_nested"_s);
        const QString old_top_fresh_sub =
            FS::pathCombine(old_top_fresh_dir, u"sub"_s);
        const QString old_top_fresh_file =
            FS::pathCombine(old_top_fresh_sub, u"recent.txt"_s);
        if (!FS::write(stale_file, "junk") ||
            !FS::write(fresh_file, "busy") ||
            !FS::write(old_top_fresh_file, "busy"))
        {
            return false;
        }
#ifndef Q_OS_WIN
        const QString link_in_temp = FS::pathCombine(temp_root, u"escape_link"_s);
        const QString nested_link = FS::pathCombine(stale_dir, u"nested_link"_s);
        if (!QFile::link(outside_dir, link_in_temp) ||
            !QFile::link(outside_dir, nested_link) ||
            !setPathMtimeHoursAgo(link_in_temp, 25) ||
            !setPathMtimeHoursAgo(nested_link, 25))
        {
            return false;
        }
#endif
        if (!setPathMtimeHoursAgo(stale_file, 25) ||
            !setPathMtimeHoursAgo(stale_dir, 25) ||
            !setPathMtimeHoursAgo(old_top_fresh_sub, 25) ||
            !setPathMtimeHoursAgo(old_top_fresh_dir, 25))
        {
            return false;
        }

        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"import"_s, sample_zip},
            nullptr);
        const QByteArray out = capture.readAll();
        if (rc != 0 || QFileInfo::exists(stale_dir) ||
            !QFileInfo::exists(fresh_file) ||
            !QFileInfo::exists(old_top_fresh_file) ||
            !QFileInfo::exists(outside_file) ||
            !QFileInfo::exists(
                FS::pathCombine(data_dir, u"instances"_s, u"demo"_s,
                                u"instance.cfg"_s)) ||
            !QFileInfo::exists(
                FS::pathCombine(data_dir, u"instances"_s, u"sample"_s,
                                u"instance.cfg"_s)))
        {
            std::fprintf(stderr,
                         "FAIL [modpackImportCleansStaleStaging/clean]: rc=%d "
                         "stale_exists=%d fresh_exists=%d nested_fresh=%d "
                         "outside_exists=%d out=%s\n",
                         rc, QFileInfo::exists(stale_dir) ? 1 : 0,
                         QFileInfo::exists(fresh_file) ? 1 : 0,
                         QFileInfo::exists(old_top_fresh_file) ? 1 : 0,
                         QFileInfo::exists(outside_file) ? 1 : 0,
                         out.constData());
            return false;
        }
    }

    // 2) When another PolyMC holds the data folder lock, even old entries in
    // .LAUNCHER_TEMP must NOT be cleaned.
    {
        const QString data_dir = FS::pathCombine(tmp.path(), u"data_locked"_s);
        if (!QDir().mkpath(data_dir) || !populateSampleDataDir(data_dir))
        {
            return false;
        }
        const QString active_dir = FS::pathCombine(
            data_dir, u"instances"_s, u".LAUNCHER_TEMP"_s, u"active_peer"_s);
        const QString active_file =
            FS::pathCombine(active_dir, u"in_progress.txt"_s);
        if (!FS::write(active_file, "busy") ||
            !setPathMtimeHoursAgo(active_file, 25) ||
            !setPathMtimeHoursAgo(active_dir, 25))
        {
            return false;
        }
        const QString canonical = QDir(data_dir).canonicalPath();
        const ApplicationId app_id = ApplicationId::fromPath(canonical);
        PeerServerThread peer(app_id);
        peer.start();
        if (!peer.waitUntilReady())
        {
            peer.quit();
            peer.wait();
            return false;
        }

        const int rc_import = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"import"_s, sample_zip},
            nullptr);
        const int rc_legacy = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s, sample_zip},
            nullptr);
        peer.quit();
        peer.wait();

        if (rc_import != Cli::toInt(Cli::ExitCode::AlreadyRunning) ||
            rc_legacy != 0 || !QFileInfo::exists(active_file))
        {
            std::fprintf(stderr,
                         "FAIL [modpackImportCleansStaleStaging/locked]: "
                         "rc_import=%d rc_legacy=%d active_exists=%d\n",
                         rc_import, rc_legacy,
                         QFileInfo::exists(active_file) ? 1 : 0);
            return false;
        }
    }

    std::fprintf(stderr, "PASS [modpackImportCleansStaleStaging]\n");
    return true;
}

bool test_modpackUpdateOfflineAndFailureSafety()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    if (!QDir().mkpath(data_dir) || !QDir().mkpath(pack_dir))
    {
        return false;
    }

    const QString v1_pack = FS::pathCombine(pack_dir, u"pack_v1.mrpack"_s);
    const QString v2_pack = FS::pathCombine(pack_dir, u"pack_v2.mrpack"_s);
    const QString broken_pack = FS::pathCombine(pack_dir, u"broken.mrpack"_s);

    const QByteArray v1_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "1.0.0",
        "name": "UpdatePack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";
    const QByteArray v2_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "2.0.0",
        "name": "UpdatePack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";

    if (!createZipWithEntries(
            v1_pack,
            {{u"modrinth.index.json"_s, v1_index},
             {u"overrides/config/old_only.txt"_s, "v1-only"},
             {u"overrides/config/shared.txt"_s, "v1-shared"}}) ||
        !createZipWithEntries(
            v2_pack,
            {{u"modrinth.index.json"_s, v2_index},
             {u"overrides/config/new_only.txt"_s, "v2-only"},
             {u"overrides/config/shared.txt"_s, "v2-shared"}}) ||
        !createZipWithEntries(
            broken_pack,
            {{u"modrinth.index.json"_s, "{broken json"},
             {u"overrides/config/corrupt.txt"_s, "should-never-appear"}}))
    {
        return false;
    }

    // 1) Import v1.
    QString instance_id;
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"import"_s, v1_pack},
            nullptr);
        const QByteArray out = capture.readAll();
        const QJsonObject obj = QJsonDocument::fromJson(out).object();
        instance_id = obj.value("id"_L1).toString();
        if (rc != 0 || instance_id.isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [modpackUpdate/import-v1]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    const QString mc_dir =
        FS::pathCombine(data_dir, u"instances"_s, instance_id, u".minecraft"_s);
    const QString old_cfg = FS::pathCombine(mc_dir, u"config/old_only.txt"_s);
    const QString new_cfg = FS::pathCombine(mc_dir, u"config/new_only.txt"_s);
    const QString shared_cfg = FS::pathCombine(mc_dir, u"config/shared.txt"_s);
    const QString user_mod = FS::pathCombine(mc_dir, u"mods/user_mod.jar"_s);
    const QString user_world =
        FS::pathCombine(mc_dir, u"saves/MyWorld/level.dat"_s);

    if (!FS::write(user_mod, "user-mod-bytes") ||
        !FS::write(user_world, "user-world-bytes"))
    {
        return false;
    }

    // 2) Update to v2 with --yes: old pack file removed, new added, shared
    // updated, user mod and user world preserved.
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"update"_s, instance_id, v2_pack, u"--yes"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QJsonObject obj = QJsonDocument::fromJson(out).object();
        if (rc != 0 || !obj.value("updated"_L1).toBool() ||
            QFileInfo::exists(old_cfg) ||
            FS::read(new_cfg).valueOr(QByteArray()) != "v2-only" ||
            FS::read(shared_cfg).valueOr(QByteArray()) != "v2-shared" ||
            FS::read(user_mod).valueOr(QByteArray()) != "user-mod-bytes" ||
            FS::read(user_world).valueOr(QByteArray()) != "user-world-bytes")
        {
            std::fprintf(
                stderr,
                "FAIL [modpackUpdate/v2]: rc=%d old_exists=%d new=%s shared=%s "
                "user_mod=%d user_world=%d out=%s\n",
                rc, QFileInfo::exists(old_cfg) ? 1 : 0,
                FS::read(new_cfg).valueOr(QByteArray()).constData(),
                FS::read(shared_cfg).valueOr(QByteArray()).constData(),
                QFileInfo::exists(user_mod) ? 1 : 0,
                QFileInfo::exists(user_world) ? 1 : 0, out.constData());
            return false;
        }
    }

    // 3) Broken pack fails without changing any game file.
    const QList<DirEntrySnapshot> before_broken = snapshotDirectory(mc_dir);
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"update"_s, instance_id, broken_pack, u"--yes"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QList<DirEntrySnapshot> after_broken = snapshotDirectory(mc_dir);
        if (rc == 0 || before_broken != after_broken)
        {
            std::fprintf(stderr,
                         "FAIL [modpackUpdate/broken]: rc=%d unchanged=%d "
                         "out=%s\n",
                         rc, before_broken == after_broken ? 1 : 0,
                         out.constData());
            return false;
        }
    }

    std::fprintf(stderr, "PASS [modpackUpdateOfflineAndFailureSafety]\n");
    return true;
}

bool test_legacyImportActionRequiredHint()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    if (!QDir().mkpath(data_dir) || !QDir().mkpath(pack_dir))
    {
        return false;
    }

    const QString untrusted_pack =
        FS::pathCombine(pack_dir, u"untrusted.mrpack"_s);
    const QByteArray mr_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "1.0.0",
        "name": "UntrustedPack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";
    if (!createZipWithEntries(
            untrusted_pack,
            {{u"modrinth.index.json"_s, mr_index},
             {u"overrides/mods/bundled.jar"_s, "jar"}}))
    {
        return false;
    }

    StdoutCapture capture;
    const int rc = runApp(
        {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s, untrusted_pack},
        nullptr);
    const QByteArray out = capture.readAll();
    const QString msg = QJsonDocument::fromJson(out)
                            .object()
                            .value("error"_L1)
                            .toObject()
                            .value("message"_L1)
                            .toString();
    const QFileInfo pack_info(untrusted_pack);
    const QString canonical_pack = pack_info.canonicalFilePath();
    QString quoted_source = canonical_pack.isEmpty()
                                ? pack_info.absoluteFilePath()
                                : canonical_pack;
    bool needs_quotes = false;
    for (const QChar ch : std::as_const(quoted_source))
    {
        if (ch.isSpace() || ch == u'"' || ch == u'\'')
        {
            needs_quotes = true;
            break;
        }
    }
    if (needs_quotes)
    {
        quoted_source.replace(u'\\', u"\\\\"_s);
        quoted_source.replace(u'"', u"\\\""_s);
        quoted_source = u'"' + quoted_source + u'"';
    }
    const QString expected_cmd =
        u"polymc modpack import %1 --allow-untrusted"_s.arg(quoted_source);
    if (rc != Cli::toInt(Cli::ExitCode::UserActionNeeded) ||
        !msg.contains(expected_cmd))
    {
        std::fprintf(stderr,
                     "FAIL [legacyImportActionRequiredHint]: rc=%d "
                     "expected='%s' msg='%s'\n",
                     rc, qPrintable(expected_cmd), qPrintable(msg));
        return false;
    }

    std::fprintf(stderr, "PASS [legacyImportActionRequiredHint]\n");
    return true;
}

#ifndef Q_OS_WIN
class SlowDownloadInterruptHandler : public QObject
{
    Q_OBJECT

public:
    explicit SlowDownloadInterruptHandler(QTcpServer* server,
                                          QObject* parent = nullptr)
        : QObject(parent), m_server(server)
    {
        connect(m_server, &QTcpServer::newConnection, this,
                &SlowDownloadInterruptHandler::onNewConnection);
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* sock = m_server->nextPendingConnection())
        {
            connect(sock, &QTcpSocket::readyRead, this,
                    &SlowDownloadInterruptHandler::onSocketReadyRead);
            connect(sock, &QTcpSocket::disconnected, sock,
                    &QObject::deleteLater);
        }
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QTcpSocket*>(sender());
        if (!sock || m_sent)
        {
            return;
        }
        const QByteArray req = sock->readAll();
        if (req.isEmpty())
        {
            return;
        }
        m_sent = true;
        QByteArray header =
            "HTTP/1.1 200 OK\r\nContent-Length: 10000000\r\n\r\n";
        header.append(QByteArray(1024, 'x'));
        sock->write(header);
        sock->flush();
        QTimer::singleShot(100, this,
                           &SlowDownloadInterruptHandler::sendInterrupt);
    }

    void sendInterrupt()
    {
        std::raise(SIGINT);
    }

private:
    QTcpServer* m_server = nullptr;
    bool m_sent = false;
};

class SlowDownloadInterruptServerThread : public QThread
{
public:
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
        return m_port != 0;
    }

    quint16 port() const
    {
        QMutexLocker locker(&m_mutex);
        return m_port;
    }

protected:
    void run() override
    {
        QTcpServer server;
        const bool ok = server.listen(QHostAddress::LocalHost, 0);
        SlowDownloadInterruptHandler handler(&server);
        {
            QMutexLocker locker(&m_mutex);
            m_port = ok ? server.serverPort() : 0;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (ok)
        {
            exec();
        }
    }

private:
    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    quint16 m_port = 0;
};

bool test_modpackImportInterruptCleansStaging()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    if (!QDir().mkpath(data_dir))
    {
        return false;
    }

    SlowDownloadInterruptServerThread srv;
    if (!startListeningWithPrepApp(srv))
    {
        return false;
    }

    const QString url =
        u"http://127.0.0.1:%1/slow.mrpack"_s.arg(srv.port());
    StdoutCapture capture;
    const int rc = runApp(
        {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
         u"import"_s, url},
        nullptr);
    const QByteArray out = capture.readAll();

    srv.quit();
    srv.wait();

    const QJsonObject err_obj =
        QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
    const QString temp_root =
        FS::pathCombine(data_dir, u"instances"_s, u".LAUNCHER_TEMP"_s);
    const QStringList leftovers = QDir(temp_root).entryList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);

    if (rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
        err_obj.value("message"_L1).toString() != "Interrupted."_L1 ||
        !leftovers.isEmpty())
    {
        std::fprintf(stderr,
                     "FAIL [modpackImportInterruptCleansStaging]: rc=%d "
                     "leftovers=%zu out=%s\n",
                     rc, static_cast<size_t>(leftovers.size()),
                     out.constData());
        return false;
    }

    std::fprintf(stderr, "PASS [modpackImportInterruptCleansStaging]\n");
    return true;
}
#endif

class HeadlessInstallStageCommand : public Cli::Command
{
    Q_OBJECT

public:
    enum class Mode
    {
        GtnhDefaultPrompt,
        ModrinthById,
        FlameById,
    };

    HeadlessInstallStageCommand(Mode mode, QString archive_path,
                                QObject* parent = nullptr)
        : Command(parent),
          m_mode(mode),
          m_archive_path(std::move(archive_path))
    {
    }

    QString group() const override
    {
        return u"test-install"_s;
    }
    QString summary() const override
    {
        return u"Stage headless pack install"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        m_context = context;
        auto* task = new InstanceImportTask(QUrl::fromLocalFile(m_archive_path),
                                            nullptr, true);
        ModPlatform::ModpackInstallPolicy policy;
        policy.prompt_mode = ModPlatform::PromptMode::Headless;

        if (m_mode == Mode::GtnhDefaultPrompt)
        {
            task->setManagedMultiMCPack(u"gtnh"_s,
                                        u"com.gtnewhorizons.gtnh"_s,
                                        u"GT New Horizons"_s, u"2.8.0"_s,
                                        u"17"_s);
            task->setName(u"GT New Horizons 2.8.0"_s);
        }
        else if (m_mode == Mode::ModrinthById)
        {
            task->setModrinthSource(Modrinth::Source{}, u"mr-proj-1"_s,
                                    u"ver-2"_s);
            task->setName(InstanceName(u"Different Listing MR"_s, u"2.0.0"_s));
        }
        else
        {
            task->setFlamePack(u"77777"_s, u"file-2"_s);
            task->setName(InstanceName(u"Different Listing CF"_s, u"2.0"_s));
        }

        task->setInstallPolicy(policy);
        Task* wrapped = m_context.m_app->instances()->wrapInstanceTask(task);
        m_staging.reset(qobject_cast<InstanceStaging*>(wrapped));
        if (!m_staging)
        {
            delete wrapped;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        connect(m_staging.get(), &Task::finished, this,
                &HeadlessInstallStageCommand::onFinished);
        m_staging->start();
    }

private Q_SLOTS:
    void onFinished()
    {
        auto staging = std::move(m_staging);
        if (!staging || !staging->wasSuccessful())
        {
            if (m_context.m_output)
            {
                m_context.m_output->writeError(
                    Cli::ExitCode::GeneralFailure,
                    staging ? staging->failReason() : u"staging failed"_s);
            }
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }
        QJsonObject obj;
        obj.insert(u"id"_s, staging->committedInstanceId());
        if (m_context.m_output)
        {
            m_context.m_output->writeJson(obj);
        }
        finish(Cli::ExitCode::Success);
    }

private:
    Mode m_mode;
    QString m_archive_path;
    Cli::Context m_context;
    unique_qobject_ptr<InstanceStaging> m_staging;
};

bool createManagedTestInstance(const QString& data_dir, const QString& folder,
                               const QString& type, const QString& pack_id,
                               const QString& pack_name,
                               const QString& version_id,
                               const QString& version_name,
                               const QByteArray& sentinel_bytes)
{
    const QString root = FS::pathCombine(data_dir, u"instances"_s, folder);
    if (!FS::ensureFolderPathExists(root))
    {
        return false;
    }
    auto global_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(data_dir, u"polymc.cfg"_s));
    auto inst_settings = std::make_shared<SettingsObject>(
        FS::pathCombine(root, u"instance.cfg"_s));
    MinecraftInstance inst(global_settings, inst_settings, root);
    inst.setName(folder);
    inst.setManagedPack(type, pack_id, pack_name, version_id, version_name);
    inst.saveNow();

    const QString mc_dir = FS::pathCombine(root, u".minecraft"_s);
    return FS::write(FS::pathCombine(mc_dir, u"config/keep.txt"_s),
                         sentinel_bytes) &&
           FS::write(FS::pathCombine(mc_dir, u"config/pack.txt"_s),
                         "v1-pack\n");
}

bool test_headlessExistingInstanceNeverUpdated()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    if (!QDir().mkpath(data_dir) || !QDir().mkpath(pack_dir))
    {
        return false;
    }

    if (!createManagedTestInstance(data_dir, u"Renamed MR"_s, u"modrinth"_s,
                                   u"mr-proj-1"_s, u"Shared MR Pack"_s,
                                   u"ver-1"_s, u"1.0.0"_s, "mr-sentinel\n") ||
        !createManagedTestInstance(data_dir, u"Renamed CF"_s, u"flame"_s,
                                   u"77777"_s, u"Shared CF Pack"_s, u"file-1"_s,
                                   u"1.0"_s, "cf-sentinel\n") ||
        !createManagedTestInstance(
            data_dir, u"My GTNH"_s, u"gtnh"_s, u"com.gtnewhorizons.gtnh"_s,
            u"GT New Horizons"_s, u"2.7.0"_s, u"2.7.0"_s, "gtnh-sentinel\n"))
    {
        return false;
    }

    const QString mr_root =
        FS::pathCombine(data_dir, u"instances"_s, u"Renamed MR"_s);
    const QString cf_root =
        FS::pathCombine(data_dir, u"instances"_s, u"Renamed CF"_s);
    const QString gtnh_root =
        FS::pathCombine(data_dir, u"instances"_s, u"My GTNH"_s);
    const QList<DirEntrySnapshot> mr_before = snapshotDirectory(mr_root);
    const QList<DirEntrySnapshot> cf_before = snapshotDirectory(cf_root);
    const QList<DirEntrySnapshot> gtnh_before = snapshotDirectory(gtnh_root);
    const QByteArray mr_cfg_before =
        FS::read(FS::pathCombine(mr_root, u"instance.cfg"_s))
            .valueOr(QByteArray());
    const QByteArray cf_cfg_before =
        FS::read(FS::pathCombine(cf_root, u"instance.cfg"_s))
            .valueOr(QByteArray());
    const QByteArray gtnh_cfg_before =
        FS::read(FS::pathCombine(gtnh_root, u"instance.cfg"_s))
            .valueOr(QByteArray());

    const QString mr_pack = FS::pathCombine(pack_dir, u"mr_v2.mrpack"_s);
    const QByteArray mr_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "2.0.0",
        "name": "Shared MR Pack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";
    const QString cf_pack = FS::pathCombine(pack_dir, u"cf_v2.zip"_s);
    const QByteArray cf_manifest = R"({
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "Shared CF Pack",
        "version": "2.0",
        "overrides": "overrides",
        "minecraft": { "version": "1.20.4", "modLoaders": [] },
        "files": []
    })";
    const QString gtnh_pack = FS::pathCombine(pack_dir, u"gtnh_v2.zip"_s);
    const QByteArray gtnh_mmc_pack = R"({
        "formatVersion": 1,
        "components": [
            { "uid": "net.minecraft", "version": "1.7.10", "important": true }
        ]
    })";
    if (!createZipWithEntries(mr_pack,
                              {{u"modrinth.index.json"_s, mr_index},
                               {u"overrides/config/pack.txt"_s, "mr-v2\n"}}) ||
        !createZipWithEntries(cf_pack,
                              {{u"manifest.json"_s, cf_manifest},
                               {u"overrides/config/pack.txt"_s, "cf-v2\n"}}) ||
        !createZipWithEntries(
            gtnh_pack,
            {{u"mmc-pack.json"_s, gtnh_mmc_pack},
             {u"instance.cfg"_s, "InstanceType=OneSix\nname=GTNH 2.8.0\n"},
             {u"minecraft/config/pack.txt"_s, "gtnh-v2\n"}}))
    {
        return false;
    }

    // 1) modpack import and -I on Modrinth .mrpack matching renamed instance by
    // manifest name must each create a new instance and leave Renamed MR alone.
    QString mr_import_id;
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                               u"modpack"_s, u"import"_s, mr_pack},
                              nullptr);
        const QByteArray out = capture.readAll();
        mr_import_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || mr_import_id.isEmpty() ||
            mr_import_id == "Renamed MR"_L1)
        {
            std::fprintf(stderr,
                         "FAIL [existingNeverUpdated/mr-import]: rc=%d id=%s "
                         "out=%s\n",
                         rc, qPrintable(mr_import_id), out.constData());
            return false;
        }
    }
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s, mr_pack},
            nullptr);
        const QByteArray out = capture.readAll();
        const QString legacy_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || legacy_id.isEmpty() || legacy_id == "Renamed MR"_L1 ||
            legacy_id == mr_import_id)
        {
            std::fprintf(stderr,
                         "FAIL [existingNeverUpdated/mr-legacy-I]: rc=%d id=%s "
                         "out=%s\n",
                         rc, qPrintable(legacy_id), out.constData());
            return false;
        }
    }

    // 2) modpack import and -I on CurseForge .zip matching renamed instance by
    // manifest name must each create a new instance and leave Renamed CF alone.
    QString cf_import_id;
    {
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                               u"modpack"_s, u"import"_s, cf_pack},
                              nullptr);
        const QByteArray out = capture.readAll();
        cf_import_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || cf_import_id.isEmpty() ||
            cf_import_id == "Renamed CF"_L1)
        {
            std::fprintf(stderr,
                         "FAIL [existingNeverUpdated/cf-import]: rc=%d id=%s "
                         "out=%s\n",
                         rc, qPrintable(cf_import_id), out.constData());
            return false;
        }
    }
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"-I"_s, cf_pack},
            nullptr);
        const QByteArray out = capture.readAll();
        const QString legacy_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || legacy_id.isEmpty() || legacy_id == "Renamed CF"_L1 ||
            legacy_id == cf_import_id)
        {
            std::fprintf(stderr,
                         "FAIL [existingNeverUpdated/cf-legacy-I]: rc=%d id=%s "
                         "out=%s\n",
                         rc, qPrintable(legacy_id), out.constData());
            return false;
        }
    }

    // 3) Managed MultiMC (GTNH) install path with default Prompt policy in
    // headless mode, plus Modrinth/Flame install paths matching by ManagedPackID
    // with differing listing names, must all create new instances.
    struct InstallCase
    {
        HeadlessInstallStageCommand::Mode mode;
        QString pack_path;
        QString forbidden_id;
        const char* label;
    };
    const QList<InstallCase> cases = {
        {HeadlessInstallStageCommand::Mode::GtnhDefaultPrompt, gtnh_pack,
         u"My GTNH"_s, "gtnh-by-id"},
        {HeadlessInstallStageCommand::Mode::ModrinthById, mr_pack,
         u"Renamed MR"_s, "mr-by-id"},
        {HeadlessInstallStageCommand::Mode::FlameById, cf_pack, u"Renamed CF"_s,
         "cf-by-id"},
    };
    for (const auto& c : cases)
    {
        auto reg = std::make_unique<Cli::Registry>();
        reg->add(
            std::make_unique<HeadlessInstallStageCommand>(c.mode, c.pack_path));
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"test-install"_s},
            std::move(reg));
        const QByteArray out = capture.readAll();
        const QString new_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || new_id.isEmpty() || new_id == c.forbidden_id)
        {
            std::fprintf(stderr,
                         "FAIL [existingNeverUpdated/%s]: rc=%d id=%s out=%s\n",
                         c.label, rc, qPrintable(new_id), out.constData());
            return false;
        }
    }

    if (snapshotDirectory(mr_root) != mr_before ||
        FS::read(FS::pathCombine(mr_root, u"instance.cfg"_s))
                .valueOr(QByteArray()) != mr_cfg_before ||
        snapshotDirectory(cf_root) != cf_before ||
        FS::read(FS::pathCombine(cf_root, u"instance.cfg"_s))
                .valueOr(QByteArray()) != cf_cfg_before ||
        snapshotDirectory(gtnh_root) != gtnh_before ||
        FS::read(FS::pathCombine(gtnh_root, u"instance.cfg"_s))
                .valueOr(QByteArray()) != gtnh_cfg_before)
    {
        std::fprintf(stderr,
                     "FAIL [existingNeverUpdated]: existing instance was "
                     "modified!\n");
        return false;
    }

    std::fprintf(stderr, "PASS [headlessExistingInstanceNeverUpdated]\n");
    return true;
}

bool runTaskToCompletion(Task& task, int timeout_ms = 10000)
{
    QEventLoop loop;
    QTimer timer;
    timer.setSingleShot(true);
    QObject::connect(&task, &Task::finished, &loop, &QEventLoop::quit);
    QObject::connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    task.start();
    if (task.isRunning())
    {
        timer.start(timeout_ms);
        loop.exec();
    }
    return !task.isRunning();
}

class StandInKeyServer : public QObject
{
    Q_OBJECT

public:
    explicit StandInKeyServer(QObject* parent = nullptr) : QObject(parent)
    {
        connect(&m_server, &QTcpServer::newConnection, this,
                &StandInKeyServer::onNewConnection);
    }

    bool listen()
    {
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QUrl url() const
    {
        return QUrl(u"http://127.0.0.1:%1/api"_s.arg(m_server.serverPort()));
    }

    void setResponse(int status_code, QByteArray body)
    {
        m_status_code = status_code;
        m_body = std::move(body);
    }

    int requestCount() const noexcept
    {
        return m_request_count;
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* sock = m_server.nextPendingConnection())
        {
            ++m_request_count;
            connect(sock, &QTcpSocket::readyRead, this,
                    &StandInKeyServer::onSocketReadyRead);
            connect(sock, &QTcpSocket::disconnected, sock,
                    &QObject::deleteLater);
        }
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QTcpSocket*>(sender());
        if (!sock)
        {
            return;
        }
        const QByteArray data = sock->readAll();
        if (!data.contains("\r\n\r\n") && !data.contains("\n\n"))
        {
            return;
        }
        const QByteArray status_text = m_status_code == 200
                                           ? QByteArrayLiteral("OK")
                                           : QByteArrayLiteral("Error");
        QByteArray reply;
        reply.append("HTTP/1.1 ");
        reply.append(QByteArray::number(m_status_code));
        reply.append(' ');
        reply.append(status_text);
        reply.append("\r\nContent-Type: application/json\r\nContent-Length: ");
        reply.append(QByteArray::number(m_body.size()));
        reply.append("\r\nConnection: close\r\n\r\n");
        reply.append(m_body);
        sock->write(reply);
        sock->flush();
        sock->disconnectFromHost();
    }

private:
    QTcpServer m_server;
    int m_status_code = 200;
    QByteArray m_body;
    int m_request_count = 0;
};

class EnsureFlameKeyProbeCommand : public Cli::Command
{
public:
    explicit EnsureFlameKeyProbeCommand(bool* ok_out, QObject* parent = nullptr)
        : Command(parent), m_ok_out(ok_out)
    {
    }

    QString group() const override
    {
        return u"test-flame-key"_s;
    }
    QString summary() const override
    {
        return u"Test EnsureFlameKeyTask"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        const bool ok = runChecks(context.m_app);
        if (m_ok_out)
        {
            *m_ok_out = ok;
        }
        finish(ok ? Cli::ExitCode::Success : Cli::ExitCode::GeneralFailure);
    }

private:
    static bool runChecks(Application* app)
    {
        if (!app || !app->settings())
        {
            return false;
        }
        if (!BuildConfig.FLAME_API_KEY.isEmpty())
        {
            return true;
        }

        StandInKeyServer server;
        if (!server.listen())
        {
            return false;
        }

        // 1) No key, no consent -> ConsentRequired, zero requests.
        {
            ModPlatform::EnsureFlameKeyTask task(app, false, server.url());
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::CurseForgeKeyRequired ||
                !task.actionRequired().message.contains(u"Terms of Service"_s) ||
                server.requestCount() != 0)
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/consent]\n");
                return false;
            }
        }

        // 2) No key, empty fetch URL -> Unavailable (auth error), zero hits.
        {
            ModPlatform::EnsureFlameKeyTask task(app, true, QUrl());
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                !task.wasAuthError() || task.wasNetworkError() ||
                server.requestCount() != 0)
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/unavailable]\n");
                return false;
            }
        }

        // 3) HTTP 500 -> network_error.
        server.setResponse(500, QByteArrayLiteral(R"({"ok":false})"));
        {
            ModPlatform::EnsureFlameKeyTask task(app, true, server.url());
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                !task.wasNetworkError() || task.wasAuthError() ||
                !task.failReason().contains(
                    u"Failed to fetch CurseForge API key"_s))
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/http500]\n");
                return false;
            }
        }

        // 4) HTTP 403 -> auth_error.
        server.setResponse(403, QByteArrayLiteral(R"({"ok":false})"));
        {
            ModPlatform::EnsureFlameKeyTask task(app, true, server.url());
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                !task.wasAuthError() || task.wasNetworkError())
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/http403]\n");
                return false;
            }
        }

        // 5) HTTP 200 with empty token -> auth_error.
        server.setResponse(200,
                           QByteArrayLiteral(R"({"ok":true,"token":""})"));
        {
            ModPlatform::EnsureFlameKeyTask task(app, true, server.url());
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                !task.wasAuthError() || task.wasNetworkError())
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/empty-token]\n");
                return false;
            }
        }

        // 6) HTTP 200 with valid token -> succeeds, saves key, disables prompt.
        server.setResponse(
            200, QByteArrayLiteral(R"({"ok":true,"token":"standin-cf-key"})"));
        {
            ModPlatform::EnsureFlameKeyTask task(app, true, server.url());
            if (!runTaskToCompletion(task) || !task.wasSuccessful() ||
                app->getFlameAPIKey() != "standin-cf-key"_L1 ||
                app->settings()
                        ->get(u"FlameKeyShouldBeFetchedOnStartup"_s)
                        .toBool() ||
                !(app->capabilities() & Application::SupportsFlame))
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/http200]\n");
                return false;
            }
        }

        const int requests_after_fetch = server.requestCount();

        // 7) Key already saved -> succeeds immediately with zero new requests.
        {
            ModPlatform::EnsureFlameKeyTask task(app, false, server.url());
            if (!runTaskToCompletion(task) || !task.wasSuccessful() ||
                server.requestCount() != requests_after_fetch)
            {
                std::fprintf(stderr, "FAIL [ensureFlameKey/cached]\n");
                return false;
            }
        }

        return requests_after_fetch == 4;
    }

private:
    bool* m_ok_out = nullptr;
};

bool test_ensureFlameKeyTask()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    if (!QDir().mkpath(data_dir))
    {
        return false;
    }
    bool ok = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<EnsureFlameKeyProbeCommand>(&ok));
    const int rc =
        runApp({u"polymc"_s, u"-d"_s, data_dir, u"test-flame-key"_s},
               std::move(reg));
    if (rc != 0 || !ok)
    {
        std::fprintf(stderr, "FAIL [ensureFlameKeyTask]: rc=%d ok=%d\n", rc,
                     ok ? 1 : 0);
        return false;
    }
    std::fprintf(stderr, "PASS [ensureFlameKeyTask]\n");
    return true;
}

class HeadlessCreationPromptsCommand : public Cli::Command
{
public:
    explicit HeadlessCreationPromptsCommand(bool* ok_out,
                                            QObject* parent = nullptr)
        : Command(parent), m_ok_out(ok_out)
    {
    }

    QString group() const override
    {
        return u"test-creation-prompts"_s;
    }
    QString summary() const override
    {
        return u"Test headless Flame/Modrinth creation prompts"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        const bool ok = runChecks(context.m_app);
        if (m_ok_out)
        {
            *m_ok_out = ok;
        }
        finish(ok ? Cli::ExitCode::Success : Cli::ExitCode::GeneralFailure);
    }

private:
    static ModPlatform::ModpackInstallPolicy headlessPolicy(
        bool allow_untrusted = false)
    {
        ModPlatform::ModpackInstallPolicy policy;
        policy.prompt_mode = ModPlatform::PromptMode::Headless;
        policy.allow_untrusted_mods = allow_untrusted;
        return policy;
    }

    static bool runChecks(Application* app)
    {
        QTemporaryDir temp;
        if (!temp.isValid() || !app || !app->settings())
        {
            return false;
        }

        // 1) FlameCreationTask headless rejects dangerous override.
        {
            const QString staging =
                FS::pathCombine(temp.path(), u"flame-danger"_s);
            const QByteArray manifest = R"({
                "manifestType":"minecraftModpack",
                "manifestVersion":1,
                "name":"BadPack",
                "version":"1.0",
                "minecraft":{"version":"1.20.1","modLoaders":[]},
                "overrides":"../escape",
                "files":[]
            })";
            if (!FS::write(FS::pathCombine(staging, u"manifest.json"_s),
                               manifest))
            {
                return false;
            }
            FlameCreationTask task(staging, app->settings(), nullptr, false);
            task.setName(InstanceName(u"BadPack"_s, u"1.0"_s));
            task.setInstallPolicy(headlessPolicy(true));
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::DangerousOverride)
            {
                std::fprintf(stderr, "FAIL [headlessCreation/flame-danger]\n");
                return false;
            }
        }

        // 2) FlameCreationTask headless untrusted bundled mods.
        {
            const QByteArray manifest = R"({
                "manifestType":"minecraftModpack",
                "manifestVersion":1,
                "name":"BundledPack",
                "version":"1.0",
                "minecraft":{"version":"1.20.1","modLoaders":[]},
                "overrides":"overrides",
                "files":[]
            })";
            const QString staging =
                FS::pathCombine(temp.path(), u"flame-bundled-block"_s);
            if (!FS::write(FS::pathCombine(staging, u"manifest.json"_s),
                               manifest) ||
                !FS::write(FS::pathCombine(staging, u"overrides"_s,
                                               u"mods"_s, u"extra.jar"_s),
                               QByteArrayLiteral("jar")))
            {
                return false;
            }
            FlameCreationTask blocked_task(staging, app->settings(), nullptr,
                                           false);
            blocked_task.setName(InstanceName(u"BundledPack"_s, u"1.0"_s));
            blocked_task.setInstallPolicy(headlessPolicy(false));
            if (!runTaskToCompletion(blocked_task) ||
                blocked_task.wasSuccessful() ||
                blocked_task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::UntrustedMods ||
                blocked_task.actionRequired().untrusted_mods.size() != 1 ||
                blocked_task.actionRequired().untrusted_mods.at(0).path !=
                    "mods/extra.jar"_L1)
            {
                std::fprintf(stderr,
                             "FAIL [headlessCreation/flame-bundled-block]\n");
                return false;
            }

            const QString staging2 =
                FS::pathCombine(temp.path(), u"flame-bundled-allow"_s);
            if (!FS::write(FS::pathCombine(staging2, u"manifest.json"_s),
                               manifest) ||
                !FS::write(FS::pathCombine(staging2, u"overrides"_s,
                                               u"mods"_s, u"extra.jar"_s),
                               QByteArrayLiteral("jar")))
            {
                return false;
            }
            FlameCreationTask allowed_task(staging2, app->settings(), nullptr,
                                           false);
            allowed_task.setName(InstanceName(u"BundledPack"_s, u"1.0"_s));
            allowed_task.setInstallPolicy(headlessPolicy(true));
            if (!runTaskToCompletion(allowed_task) ||
                !allowed_task.wasSuccessful() ||
                allowed_task.untrustedMods().size() != 1)
            {
                std::fprintf(stderr,
                             "FAIL [headlessCreation/flame-bundled-allow]\n");
                return false;
            }
        }

        // 3) FlameCreationTask with files, no key, no consent stops with
        // CurseForgeKeyRequired before making any network request.
        if (BuildConfig.FLAME_API_KEY.isEmpty() &&
            !BuildConfig.FLAME_API_KEY_API_URL.isEmpty())
        {
            const QString staging =
                FS::pathCombine(temp.path(), u"flame-consent"_s);
            const QByteArray manifest = R"({
                "minecraft": { "version": "1.20.1", "modLoaders": [] },
                "manifestType": "minecraftModpack",
                "manifestVersion": 1,
                "name": "CF Consent Test",
                "version": "1.0",
                "files": [ { "projectID": 12345, "fileID": 67890, "required": true } ]
            })";
            if (!FS::write(FS::pathCombine(staging, u"manifest.json"_s),
                               manifest))
            {
                return false;
            }
            FlameCreationTask task(staging, app->settings(), nullptr, true,
                                   u"123"_s, u"456"_s);
            task.setName(u"CF Consent Test"_s);
            task.setInstallPolicy(headlessPolicy(false));
            if (!runTaskToCompletion(task) || task.wasSuccessful() ||
                task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::CurseForgeKeyRequired ||
                !task.actionRequired().message.contains(u"Terms of Service"_s))
            {
                std::fprintf(stderr, "FAIL [headlessCreation/flame-consent]\n");
                return false;
            }
        }

        // 4) ModrinthCreationTask headless external + bundled untrusted checks.
        {
            const QByteArray index_external = R"({
                "formatVersion":1,
                "game":"minecraft",
                "versionId":"1.0.0",
                "name":"ExternalPack",
                "dependencies":{"minecraft":"1.20.1"},
                "files":[{
                    "path":"mods/github-mod.jar",
                    "hashes":{"sha1":"0123456789abcdef0123456789abcdef01234567"},
                    "downloads":["https://github.com/example/mod/releases/download/v1/mod.jar"],
                    "fileSize":10
                }]
            })";

            const QString staging_trusted =
                FS::pathCombine(temp.path(), u"mr-trusted"_s);
            if (!FS::write(
                    FS::pathCombine(staging_trusted, u"modrinth.index.json"_s),
                    index_external))
            {
                return false;
            }
            ModrinthCreationTask trusted_task(staging_trusted, app->settings(),
                                              nullptr, {}, {}, {}, true);
            trusted_task.setName(InstanceName(u"ExternalPack"_s, u"1.0.0"_s));
            trusted_task.setInstallPolicy(headlessPolicy(false));
            if (!runTaskToCompletion(trusted_task) ||
                trusted_task.wasSuccessful() ||
                trusted_task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::UntrustedMods ||
                trusted_task.actionRequired().untrusted_mods.size() != 1 ||
                trusted_task.actionRequired().untrusted_mods.at(0).path !=
                    "mods/github-mod.jar"_L1 ||
                trusted_task.actionRequired().untrusted_mods.at(0).urls !=
                    QStringList({u"https://github.com/example/mod/releases/"
                                 u"download/v1/mod.jar"_s}))
            {
                std::fprintf(stderr, "FAIL [headlessCreation/mr-trusted]\n");
                return false;
            }

            const QString staging_untrusted =
                FS::pathCombine(temp.path(), u"mr-untrusted"_s);
            if (!FS::write(FS::pathCombine(staging_untrusted,
                                               u"modrinth.index.json"_s),
                               index_external) ||
                !FS::write(FS::pathCombine(staging_untrusted,
                                               u"overrides"_s, u"mods"_s,
                                               u"bundled.jar"_s),
                               QByteArrayLiteral("jar")))
            {
                return false;
            }
            ModrinthCreationTask untrusted_task(staging_untrusted,
                                                app->settings(), nullptr, {},
                                                {}, {}, false);
            untrusted_task.setName(InstanceName(u"ExternalPack"_s, u"1.0.0"_s));
            untrusted_task.setInstallPolicy(headlessPolicy(false));
            if (!runTaskToCompletion(untrusted_task) ||
                untrusted_task.wasSuccessful() ||
                untrusted_task.actionRequired().kind !=
                    ModPlatform::ActionRequiredKind::UntrustedMods ||
                untrusted_task.actionRequired().untrusted_mods.size() != 2 ||
                untrusted_task.actionRequired().untrusted_mods.at(0).path !=
                    "mods/github-mod.jar"_L1 ||
                untrusted_task.actionRequired().untrusted_mods.at(1).path !=
                    "mods/bundled.jar"_L1)
            {
                std::fprintf(stderr, "FAIL [headlessCreation/mr-untrusted]\n");
                return false;
            }

            const QByteArray index_empty = R"({
                "formatVersion":1,
                "game":"minecraft",
                "versionId":"1.0.0",
                "name":"BundledMrPack",
                "dependencies":{"minecraft":"1.20.1"},
                "files":[]
            })";
            const QString staging_allowed =
                FS::pathCombine(temp.path(), u"mr-allowed"_s);
            if (!FS::write(
                    FS::pathCombine(staging_allowed, u"modrinth.index.json"_s),
                    index_empty) ||
                !FS::write(FS::pathCombine(staging_allowed, u"overrides"_s,
                                               u"mods"_s, u"bundled.jar"_s),
                               QByteArrayLiteral("jar")))
            {
                return false;
            }
            ModrinthCreationTask allowed_task(staging_allowed, app->settings(),
                                              nullptr, {}, {}, {}, false);
            allowed_task.setName(InstanceName(u"BundledMrPack"_s, u"1.0.0"_s));
            allowed_task.setInstallPolicy(headlessPolicy(true));
            if (!runTaskToCompletion(allowed_task) ||
                !allowed_task.wasSuccessful() ||
                allowed_task.untrustedMods().size() != 1)
            {
                std::fprintf(stderr, "FAIL [headlessCreation/mr-allowed]\n");
                return false;
            }
        }

        return true;
    }

private:
    bool* m_ok_out = nullptr;
};

bool test_headlessCreationPrompts()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    if (!QDir().mkpath(data_dir))
    {
        return false;
    }
    bool ok = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(std::make_unique<HeadlessCreationPromptsCommand>(&ok));
    const int rc =
        runApp({u"polymc"_s, u"-d"_s, data_dir, u"test-creation-prompts"_s},
               std::move(reg));
    if (rc != 0 || !ok)
    {
        std::fprintf(stderr, "FAIL [headlessCreationPrompts]: rc=%d ok=%d\n", rc,
                     ok ? 1 : 0);
        return false;
    }
    std::fprintf(stderr, "PASS [headlessCreationPrompts]\n");
    return true;
}

class StandInSolderServer : public QObject
{
    Q_OBJECT

public:
    explicit StandInSolderServer(QByteArray zip_bytes,
                                 QObject* parent = nullptr)
        : QObject(parent), m_zip_bytes(std::move(zip_bytes))
    {
        connect(&m_server, &QTcpServer::newConnection, this,
                &StandInSolderServer::onNewConnection);
    }

    bool listen()
    {
        return m_server.listen(QHostAddress::LocalHost, 0);
    }

    QUrl baseUrl() const
    {
        return QUrl(u"http://127.0.0.1:%1"_s.arg(m_server.serverPort()));
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* sock = m_server.nextPendingConnection())
        {
            connect(sock, &QTcpSocket::readyRead, this,
                    &StandInSolderServer::onSocketReadyRead);
            connect(sock, &QTcpSocket::disconnected, sock,
                    &QObject::deleteLater);
        }
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QTcpSocket*>(sender());
        if (!sock)
        {
            return;
        }
        const QByteArray req = sock->readAll();
        const qsizetype line_end = req.indexOf("\r\n");
        const QByteArray first_line =
            line_end >= 0 ? req.left(line_end) : req;
        const QList<QByteArray> parts = first_line.split(' ');
        const QByteArray path = parts.size() >= 2 ? parts.at(1) : QByteArray();

        QByteArray content_type = QByteArrayLiteral("application/json");
        QByteArray body;
        int status = 200;
        if (path == "/modpack/testpack/1.0")
        {
            const QString md5 =
                QString::fromLatin1(QCryptographicHash::hash(
                                        m_zip_bytes, QCryptographicHash::Md5)
                                        .toHex());
            body = uR"({"minecraft":"1.20.4","mods":[{"name":"bulkmod","version":"1.0","md5":"%1","url":"http://127.0.0.1:%2/mods/big.zip"}]})"_s
                       .arg(md5)
                       .arg(m_server.serverPort())
                       .toUtf8();
        }
        else if (path == "/mods/big.zip")
        {
            content_type = QByteArrayLiteral("application/zip");
            body = m_zip_bytes;
        }
        else
        {
            status = 404;
            body = QByteArrayLiteral("not found");
        }

        QByteArray reply;
        reply.append("HTTP/1.1 ");
        reply.append(QByteArray::number(status));
        reply.append(status == 200 ? " OK\r\n" : " Not Found\r\n");
        reply.append("Content-Type: ");
        reply.append(content_type);
        reply.append("\r\nContent-Length: ");
        reply.append(QByteArray::number(body.size()));
        reply.append("\r\nConnection: close\r\n\r\n");
        reply.append(body);
        sock->write(reply);
        sock->flush();
        sock->disconnectFromHost();
    }

private:
    QTcpServer m_server;
    QByteArray m_zip_bytes;
};

class SolderUnpackCancelCommand : public Cli::Command
{
    Q_OBJECT

public:
    SolderUnpackCancelCommand(QByteArray zip_bytes, bool* ok_out,
                              QObject* parent = nullptr)
        : Command(parent),
          m_zip_bytes(std::move(zip_bytes)),
          m_ok_out(ok_out)
    {
    }

    QString group() const override
    {
        return u"test-solder-cancel"_s;
    }
    QString summary() const override
    {
        return u"Test Solder cancel during unpack"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        m_context = context;
        m_server = std::make_unique<StandInSolderServer>(m_zip_bytes, this);
        if (!m_server->listen() || !m_context.m_app ||
            !m_context.m_app->instances())
        {
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }

        m_solder = new Technic::SolderPackInstallTask(
            m_context.m_app->network(), m_server->baseUrl(), u"testpack"_s,
            u"1.0"_s, u"1.20.4"_s);
        m_solder->setName(u"SolderCancelPack"_s);
        m_solder->setIcon(u"default"_s);

        Task* wrapped =
            m_context.m_app->instances()->wrapInstanceTask(m_solder);
        m_staging.reset(qobject_cast<InstanceStaging*>(wrapped));
        if (!m_staging)
        {
            delete wrapped;
            finish(Cli::ExitCode::GeneralFailure);
            return;
        }

        connect(m_solder, &Task::status, this,
                &SolderUnpackCancelCommand::onSolderStatus,
                Qt::QueuedConnection);
        connect(m_staging.get(), &Task::finished, this,
                &SolderUnpackCancelCommand::onStagingFinished);
        m_staging->start();
    }

private Q_SLOTS:
    void onSolderStatus(QString status)
    {
        if (m_abort_sent || !m_staging || !m_solder ||
            status != "Extracting modpack"_L1)
        {
            return;
        }
        m_abort_sent = true;
        m_abort_returned_false = !m_staging->abort();
        m_abort_flag_set = m_solder->isAbortRequested();
    }

    void onStagingFinished()
    {
        auto staging = std::move(m_staging);
        const bool aborted =
            staging && !staging->wasSuccessful() &&
            staging->getState() == Task::State::AbortedByUser;
        const bool ok =
            m_abort_sent && m_abort_returned_false && m_abort_flag_set &&
            aborted;
        if (m_ok_out)
        {
            *m_ok_out = ok;
        }
        finish(ok ? Cli::ExitCode::Success : Cli::ExitCode::GeneralFailure);
    }

private:
    QByteArray m_zip_bytes;
    bool* m_ok_out = nullptr;
    Cli::Context m_context;
    std::unique_ptr<StandInSolderServer> m_server;
    Technic::SolderPackInstallTask* m_solder = nullptr;
    unique_qobject_ptr<InstanceStaging> m_staging;
    bool m_abort_sent = false;
    bool m_abort_returned_false = false;
    bool m_abort_flag_set = false;
};

bool test_solderUnpackCancel()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }
    const QString data_dir = FS::pathCombine(tmp.path(), u"data"_s);
    const QString zip_path = FS::pathCombine(tmp.path(), u"solder_mod.zip"_s);
    if (!QDir().mkpath(data_dir))
    {
        return false;
    }

    QList<QPair<QString, QByteArray>> entries;
    const QByteArray payload(1024, 's');
    for (int i = 0; i < 1500; ++i)
    {
        entries.append(
            {u"mods/d%1/m%2.txt"_s.arg(i / 100).arg(i, 4, 10, QChar(u'0')),
             payload});
    }
    if (!createZipWithEntries(zip_path, entries))
    {
        return false;
    }
    const auto zip_res = FS::read(zip_path);
    if (!zip_res)
    {
        return false;
    }

    bool ok = false;
    auto reg = std::make_unique<Cli::Registry>();
    reg->add(
        std::make_unique<SolderUnpackCancelCommand>(zip_res.value(), &ok));
    const int rc =
        runApp({u"polymc"_s, u"-d"_s, data_dir, u"test-solder-cancel"_s},
               std::move(reg));

    const QString inst_root = FS::pathCombine(data_dir, u"instances"_s);
    const QString temp_root = FS::pathCombine(inst_root, u".LAUNCHER_TEMP"_s);
    const QStringList temp_left = QDir(temp_root).entryList(
        QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
    const QStringList inst_entries = QDir(inst_root).entryList(
        QDir::Dirs | QDir::NoDotAndDotDot);
    if (rc != 0 || !ok || !temp_left.isEmpty() || !inst_entries.isEmpty())
    {
        std::fprintf(stderr,
                     "FAIL [solderUnpackCancel]: rc=%d ok=%d temp_left=%zu "
                     "insts=%zu\n",
                     rc, ok ? 1 : 0, static_cast<size_t>(temp_left.size()),
                     static_cast<size_t>(inst_entries.size()));
        return false;
    }
    std::fprintf(stderr, "PASS [solderUnpackCancel]\n");
    return true;
}

#ifndef Q_OS_WIN
class UnpackSignalThread : public QThread
{
public:
    explicit UnpackSignalThread(QString temp_root)
        : m_temp_root(std::move(temp_root))
    {
    }

    void requestStop() noexcept
    {
        m_stop.store(true);
    }

    bool signaled() const noexcept
    {
        return m_signaled.load();
    }

protected:
    void run() override
    {
        for (int attempt = 0; attempt < 5000 && !m_stop.load(); ++attempt)
        {
            const QDir root(m_temp_root);
            if (root.exists())
            {
                const QStringList children =
                    root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
                for (const QString& child : children)
                {
                    const QDir bulk(FS::pathCombine(m_temp_root, child,
                                                    u"overrides"_s, u"bulk"_s));
                    if (bulk.exists() &&
                        !bulk.entryList(QDir::AllEntries | QDir::NoDotAndDotDot)
                             .isEmpty())
                    {
                        m_signaled.store(true);
                        ::kill(::getpid(), SIGINT);
                        return;
                    }
                }
            }
            msleep(2);
        }
    }

private:
    QString m_temp_root;
    std::atomic<bool> m_stop{false};
    std::atomic<bool> m_signaled{false};
};

class MergeDoubleSignalThread : public QThread
{
public:
    MergeDoubleSignalThread(int read_fd, QString locked_dir)
        : m_read_fd(read_fd), m_locked_dir(std::move(locked_dir))
    {
    }

    bool signaled() const noexcept
    {
        return m_signaled.load();
    }

protected:
    void run() override
    {
        QByteArray buf;
        char chunk[256];
        for (;;)
        {
            const ssize_t n = ::read(m_read_fd, chunk, sizeof(chunk));
            if (n <= 0)
            {
                break;
            }
            if (!m_signaled.load())
            {
                buf.append(chunk, n);
                if (buf.contains("Finalizing instance"))
                {
                    m_signaled.store(true);
                    // Send two SIGINTs while locked_dir is still 0555 so the
                    // command is guaranteed to be inside isCommitting(). With
                    // InterruptWatcher::setOneShot(false), both signals are
                    // caught instead of killing the process.
                    ::kill(::getpid(), SIGINT);
                    msleep(100);
                    ::kill(::getpid(), SIGINT);
                    msleep(100);
                    ::chmod(QFile::encodeName(m_locked_dir).constData(), 0755);
                }
            }
        }
    }

private:
    int m_read_fd = -1;
    QString m_locked_dir;
    std::atomic<bool> m_signaled{false};
};

bool test_modpackUpdateUnpackAndMergeInterrupt()
{
    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString pack_dir = FS::pathCombine(tmp.path(), u"packs"_s);
    if (!QDir().mkpath(pack_dir))
    {
        return false;
    }

    const QString v1_pack = FS::pathCombine(pack_dir, u"v1.mrpack"_s);
    const QString v2_pack = FS::pathCombine(pack_dir, u"v2.mrpack"_s);
    const QString v2_merge_pack =
        FS::pathCombine(pack_dir, u"v2_merge.mrpack"_s);

    const QByteArray v1_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "1.0",
        "name": "SignalPack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";
    const QByteArray v2_index = R"({
        "formatVersion": 1,
        "game": "minecraft",
        "versionId": "2.0",
        "name": "SignalPack",
        "dependencies": { "minecraft": "1.20.4" },
        "files": []
    })";

    if (!createZipWithEntries(
            v1_pack, {{u"modrinth.index.json"_s, v1_index},
                      {u"overrides/config/old_pack.txt"_s, "old\n"},
                      {u"overrides/options.txt"_s, "default\n"}}))
    {
        return false;
    }

    QList<QPair<QString, QByteArray>> v2_entries = {
        {u"modrinth.index.json"_s, v2_index},
        {u"overrides/config/new_pack.txt"_s, "new\n"},
        {u"overrides/options.txt"_s, "v2-overwrite\n"},
    };
    const QByteArray bulk_payload(4096, 'x');
    for (int i = 0; i < 3000; ++i)
    {
        v2_entries.append(
            {u"overrides/bulk/d%1/f%2.txt"_s.arg(i / 100).arg(i, 4, 10,
                                                              QChar(u'0')),
             bulk_payload});
    }
    if (!createZipWithEntries(v2_pack, v2_entries))
    {
        return false;
    }

    QList<QPair<QString, QByteArray>> merge_entries = {
        {u"modrinth.index.json"_s, v2_index},
        {u"overrides/locked_dir/trigger.txt"_s, "merged\n"},
        {u"overrides/config/new_pack.txt"_s, "new-merged\n"},
    };
    for (int i = 0; i < 500; ++i)
    {
        merge_entries.append(
            {u"overrides/bulk/d%1/f%2.txt"_s.arg(i / 100).arg(i, 4, 10,
                                                              QChar(u'0')),
             bulk_payload});
    }
    if (!createZipWithEntries(v2_merge_pack, merge_entries))
    {
        return false;
    }

    // 1) SIGINT during unpacking on modpack update: instance untouched,
    // staging removed, exit 1 ("Interrupted.").
    {
        const QString data_dir = FS::pathCombine(tmp.path(), u"d_unpack"_s);
        if (!QDir().mkpath(data_dir))
        {
            return false;
        }
        StdoutCapture init_cap;
        const int rc_init = runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                                    u"modpack"_s, u"import"_s, v1_pack},
                                   nullptr);
        const QString inst_id =
            QJsonDocument::fromJson(init_cap.readAll())
                .object()
                .value("id"_L1)
                .toString();
        if (rc_init != 0 || inst_id.isEmpty())
        {
            std::fprintf(stderr, "FAIL [updateUnpackInterrupt/init]\n");
            return false;
        }

        const QString inst_root =
            FS::pathCombine(data_dir, u"instances"_s, inst_id);
        const QString mc_dir = FS::pathCombine(inst_root, u".minecraft"_s);
        if (!FS::write(FS::pathCombine(mc_dir, u"options.txt"_s),
                           "user-edited\n") ||
            !FS::write(FS::pathCombine(mc_dir, u"config/user_keep.txt"_s),
                           "mine\n"))
        {
            return false;
        }
        const QList<DirEntrySnapshot> before_snap =
            snapshotDirectory(inst_root);

        const QString temp_root =
            FS::pathCombine(data_dir, u"instances"_s, u".LAUNCHER_TEMP"_s);
        UnpackSignalThread watcher(temp_root);
        watcher.start();
        StdoutCapture capture;
        const int rc = runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                               u"modpack"_s, u"update"_s, inst_id, v2_pack,
                               u"--yes"_s},
                              nullptr);
        watcher.requestStop();
        watcher.wait();

        const QByteArray out = capture.readAll();
        const QString err_msg = QJsonDocument::fromJson(out)
                                    .object()
                                    .value("error"_L1)
                                    .toObject()
                                    .value("message"_L1)
                                    .toString();
        const QList<DirEntrySnapshot> after_snap = snapshotDirectory(inst_root);
        const QStringList leftovers = QDir(temp_root).entryList(
            QDir::AllEntries | QDir::Hidden | QDir::System |
            QDir::NoDotAndDotDot);

        if (!watcher.signaled() ||
            rc != Cli::toInt(Cli::ExitCode::GeneralFailure) ||
            err_msg != "Interrupted."_L1 || after_snap != before_snap ||
            !leftovers.isEmpty())
        {
            std::fprintf(
                stderr,
                "FAIL [updateUnpackInterrupt]: signaled=%d rc=%d snap_same=%d "
                "leftovers=%zu out=%s\n",
                watcher.signaled() ? 1 : 0, rc,
                after_snap == before_snap ? 1 : 0,
                static_cast<size_t>(leftovers.size()), out.constData());
            return false;
        }
    }

    // 2) Double SIGINT during merge backoff: both signals caught cleanly,
    // update retries and finishes with exit 0 and complete files.
    {
        const QString data_dir = FS::pathCombine(tmp.path(), u"d_merge"_s);
        if (!QDir().mkpath(data_dir))
        {
            return false;
        }
        StdoutCapture init_cap;
        const int rc_init = runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                                    u"modpack"_s, u"import"_s, v1_pack},
                                   nullptr);
        const QString inst_id =
            QJsonDocument::fromJson(init_cap.readAll())
                .object()
                .value("id"_L1)
                .toString();
        if (rc_init != 0 || inst_id.isEmpty())
        {
            std::fprintf(stderr, "FAIL [mergeDoubleInterrupt/init]\n");
            return false;
        }

        const QString inst_root =
            FS::pathCombine(data_dir, u"instances"_s, inst_id);
        const QString locked_dir =
            FS::pathCombine(inst_root, u".minecraft"_s, u"locked_dir"_s);
        if (!QDir().mkpath(locked_dir) ||
            ::chmod(QFile::encodeName(locked_dir).constData(), 0555) != 0)
        {
            return false;
        }

        const QByteArray probe_path = QFile::encodeName(
            FS::pathCombine(locked_dir, u".write_probe"_s));
        const int probe_fd =
            ::open(probe_path.constData(), O_CREAT | O_WRONLY | O_TRUNC, 0600);
        if (probe_fd >= 0)
        {
            ::close(probe_fd);
            ::unlink(probe_path.constData());
            ::chmod(QFile::encodeName(locked_dir).constData(), 0755);
            std::fprintf(
                stderr,
                "SKIP [mergeDoubleInterrupt]: process ignores chmod 0555\n");
        }
        else
        {
            int pipe_fds[2] = {-1, -1};
            if (::pipe(pipe_fds) != 0)
            {
                ::chmod(QFile::encodeName(locked_dir).constData(), 0755);
                return false;
            }
            std::fflush(stderr);
            const int saved_stderr = ::dup(STDERR_FILENO);
            ::dup2(pipe_fds[1], STDERR_FILENO);

            MergeDoubleSignalThread watcher(pipe_fds[0], locked_dir);
            watcher.start();
            StdoutCapture capture;
            const int rc =
                runApp({u"polymc"_s, u"-d"_s, data_dir, u"--json"_s,
                        u"modpack"_s, u"update"_s, inst_id, v2_merge_pack,
                        u"--yes"_s},
                       nullptr);
            std::fflush(stderr);
            ::dup2(saved_stderr, STDERR_FILENO);
            ::close(saved_stderr);
            ::close(pipe_fds[1]);
            watcher.wait();
            ::close(pipe_fds[0]);
            ::chmod(QFile::encodeName(locked_dir).constData(), 0755);

            const QByteArray out = capture.readAll();
            const QString temp_root =
                FS::pathCombine(data_dir, u"instances"_s, u".LAUNCHER_TEMP"_s);
            const QStringList leftovers = QDir(temp_root).entryList(
                QDir::AllEntries | QDir::Hidden | QDir::System |
                QDir::NoDotAndDotDot);
            const bool trigger_ok = QFileInfo::exists(
                FS::pathCombine(locked_dir, u"trigger.txt"_s));
            const bool bulk_ok = QFileInfo::exists(FS::pathCombine(
                inst_root, u".minecraft"_s, u"bulk/d4/f0499.txt"_s));
            if (!watcher.signaled() || rc != 0 || !trigger_ok || !bulk_ok ||
                !leftovers.isEmpty())
            {
                std::fprintf(stderr,
                             "FAIL [mergeDoubleInterrupt]: signaled=%d rc=%d "
                             "trigger=%d bulk=%d leftovers=%zu out=%s\n",
                             watcher.signaled() ? 1 : 0, rc,
                             trigger_ok ? 1 : 0, bulk_ok ? 1 : 0,
                             static_cast<size_t>(leftovers.size()),
                             out.constData());
                return false;
            }
        }
    }

    std::fprintf(stderr, "PASS [modpackUpdateUnpackAndMergeInterrupt]\n");
    return true;
}
#endif

#ifndef QT_NO_SSL
struct StandInFlameRequest
{
    QString host;
    QString method;
    QString path;
    QString api_key;
};

class TlsConnectProxyServer : public QTcpServer
{
    Q_OBJECT

public:
    explicit TlsConnectProxyServer(QObject* parent = nullptr)
        : QTcpServer(parent)
    {
    }

protected:
    void incomingConnection(qintptr handle) override
    {
        auto* sock = new QSslSocket(this);
        if (!sock->setSocketDescriptor(handle))
        {
            delete sock;
            return;
        }
        addPendingConnection(sock);
    }
};

class StandInFlameProxyHandler : public QObject
{
    Q_OBJECT

public:
    StandInFlameProxyHandler(TlsConnectProxyServer* server,
                             const QSslConfiguration& ssl_config,
                             QString key_host, QMutex* mutex,
                             QList<StandInFlameRequest>* requests,
                             std::atomic<int>* key_status,
                             std::atomic<bool>* hold_key,
                             std::atomic<int>* key_requests,
                             QObject* parent = nullptr)
        : QObject(parent),
          m_server(server),
          m_ssl_config(ssl_config),
          m_key_host(std::move(key_host)),
          m_mutex(mutex),
          m_requests(requests),
          m_key_status(key_status),
          m_hold_key(hold_key),
          m_key_requests(key_requests)
    {
        connect(m_server, &QTcpServer::newConnection, this,
                &StandInFlameProxyHandler::onNewConnection);
    }

private Q_SLOTS:
    void onNewConnection()
    {
        while (QTcpSocket* raw = m_server->nextPendingConnection())
        {
            auto* sock = qobject_cast<QSslSocket*>(raw);
            if (!sock)
            {
                raw->deleteLater();
                continue;
            }
            m_conns.insert(sock, ConnState{});
            connect(sock, &QIODevice::readyRead, this,
                    &StandInFlameProxyHandler::onSocketReadyRead);
            connect(sock, &QAbstractSocket::disconnected, this,
                    &StandInFlameProxyHandler::onSocketDisconnected);
        }
    }

    void onSocketDisconnected()
    {
        auto* sock = qobject_cast<QSslSocket*>(sender());
        if (!sock)
        {
            return;
        }
        m_conns.remove(sock);
        sock->deleteLater();
    }

    void onSocketReadyRead()
    {
        auto* sock = qobject_cast<QSslSocket*>(sender());
        if (!sock)
        {
            return;
        }
        auto it = m_conns.find(sock);
        if (it == m_conns.end())
        {
            return;
        }
        ConnState& state = it.value();
        state.buffer.append(sock->readAll());

        if (!state.tunnel_established)
        {
            const qsizetype header_end = state.buffer.indexOf("\r\n\r\n");
            if (header_end < 0)
            {
                return;
            }
            const qsizetype line_end = state.buffer.indexOf('\n');
            const QByteArray first_line =
                (line_end >= 0 ? state.buffer.left(line_end) : state.buffer)
                    .trimmed();
            const QList<QByteArray> parts = first_line.split(' ');
            if (parts.size() < 2 || parts.at(0) != "CONNECT")
            {
                writeHttp(sock, 502, "Bad Gateway", "text/plain", {});
                return;
            }
            const QString host_port = QString::fromUtf8(parts.at(1));
            const qsizetype colon = host_port.lastIndexOf(u':');
            state.target_host =
                (colon > 0 ? host_port.left(colon) : host_port).toLower();
            state.buffer.clear();
            state.tunnel_established = true;
            sock->write("HTTP/1.1 200 Connection Established\r\n\r\n");
            sock->flush();
            if (sock->bytesToWrite() > 0)
            {
                sock->waitForBytesWritten(1000);
            }
            sock->setSslConfiguration(m_ssl_config);
            sock->startServerEncryption();
            return;
        }

        const qsizetype header_end = state.buffer.indexOf("\r\n\r\n");
        if (header_end < 0)
        {
            return;
        }
        const QByteArray header_block = state.buffer.left(header_end);
        const QList<QByteArray> lines = header_block.split('\n');
        if (lines.isEmpty())
        {
            return;
        }
        const QList<QByteArray> req_parts = lines.at(0).trimmed().split(' ');
        if (req_parts.size() < 2)
        {
            return;
        }
        const QString method = QString::fromUtf8(req_parts.at(0));
        const QString path = QString::fromUtf8(req_parts.at(1));

        int content_length = 0;
        QString api_key;
        for (qsizetype i = 1; i < lines.size(); ++i)
        {
            const QByteArray line = lines.at(i).trimmed();
            const qsizetype sep = line.indexOf(':');
            if (sep <= 0)
            {
                continue;
            }
            const QByteArray name = line.left(sep).trimmed().toLower();
            const QByteArray value = line.mid(sep + 1).trimmed();
            if (name == "content-length")
            {
                bool ok = false;
                const int parsed = value.toInt(&ok);
                if (ok && parsed >= 0)
                {
                    content_length = parsed;
                }
            }
            else if (name == "x-api-key")
            {
                api_key = QString::fromUtf8(value);
            }
        }

        const qsizetype body_start = header_end + 4;
        if (state.buffer.size() < body_start + content_length)
        {
            return;
        }
        const QByteArray body = state.buffer.mid(body_start, content_length);
        state.buffer.clear();

        {
            QMutexLocker locker(m_mutex);
            m_requests->append({state.target_host, method, path, api_key});
        }

        if (state.target_host == m_key_host)
        {
            m_key_requests->fetch_add(1, std::memory_order_release);
            if (m_hold_key->load(std::memory_order_acquire))
            {
                return;
            }
            const int status = m_key_status->load(std::memory_order_acquire);
            if (status != 200)
            {
                writeHttp(sock, status, "Error", "application/json",
                          QByteArrayLiteral("{\"ok\":false}"));
                return;
            }
            writeHttp(sock, 200, "OK", "application/json",
                      QByteArrayLiteral(
                          "{\"ok\":true,\"token\":\"standin-cf-key\"}"));
            return;
        }

        if (state.target_host == "api.curseforge.com"_L1)
        {
            if (api_key != "standin-cf-key"_L1)
            {
                writeHttp(sock, 403, "Forbidden", "application/json",
                          QByteArrayLiteral("{\"error\":\"missing key\"}"));
                return;
            }
            if (path == "/v1/mods/files"_L1)
            {
                const QJsonArray file_ids = QJsonDocument::fromJson(body)
                                                .object()
                                                .value("fileIds"_L1)
                                                .toArray();
                QJsonArray data;
                for (const QJsonValue& val : file_ids)
                {
                    const int id = val.toInt();
                    if (id == 67890)
                    {
                        data.append(
                            QJsonDocument::fromJson(
                                QByteArrayLiteral(
                                    "{\"id\":67890,\"modId\":12345,"
                                    "\"fileName\":\"oldmod.jar\","
                                    "\"downloadUrl\":\"https://edge.forgecdn.net/files/67/890/oldmod.jar\","
                                    "\"fileLength\":13,"
                                    "\"hashes\":[{\"value\":\"1111111111111111111111111111111111111111\",\"algo\":1}]}"))
                                .object());
                    }
                    else if (id == 99999)
                    {
                        const QByteArray expected_sha1 =
                            QCryptographicHash::hash(
                                QByteArrayLiteral("new-mod-bytes"),
                                QCryptographicHash::Sha1)
                                .toHex();
                        QJsonObject file_obj =
                            QJsonDocument::fromJson(
                                QByteArrayLiteral(
                                    "{\"id\":99999,\"modId\":54321,"
                                    "\"fileName\":\"newmod.jar\","
                                    "\"downloadUrl\":\"https://edge.forgecdn.net/files/99/999/newmod.jar\","
                                    "\"fileLength\":13}"))
                                .object();
                        QJsonObject hash_obj;
                        hash_obj.insert(u"value"_s,
                                        QString::fromLatin1(expected_sha1));
                        hash_obj.insert(u"algo"_s, 1);
                        file_obj.insert(u"hashes"_s, QJsonArray{hash_obj});
                        data.append(file_obj);
                    }
                }
                QJsonObject resp;
                resp.insert(u"data"_s, data);
                writeHttp(sock, 200, "OK", "application/json",
                          QJsonDocument(resp).toJson(QJsonDocument::Compact));
                return;
            }
            if (path == "/v1/mods"_L1)
            {
                writeHttp(
                    sock, 200, "OK", "application/json",
                    QByteArrayLiteral(
                        "{\"data\":[{\"id\":12345,\"classId\":6},"
                        "{\"id\":54321,\"classId\":6}]}"));
                return;
            }
            if (path == "/v1/fingerprints"_L1)
            {
                writeHttp(sock, 200, "OK", "application/json",
                          QByteArrayLiteral(
                              "{\"data\":{\"exactMatches\":[]}}"));
                return;
            }
            writeHttp(sock, 404, "Not Found", "application/json",
                      QByteArrayLiteral("{\"error\":\"not found\"}"));
            return;
        }

        if (state.target_host == "edge.forgecdn.net"_L1 &&
            path == "/files/99/999/newmod.jar"_L1)
        {
            writeHttp(sock, 200, "OK", "application/java-archive",
                      QByteArrayLiteral("new-mod-bytes"));
            return;
        }

        writeHttp(sock, 502, "Bad Gateway", "text/plain", {});
    }

private:
    struct ConnState
    {
        bool tunnel_established = false;
        QString target_host;
        QByteArray buffer;
    };

    static void writeHttp(QSslSocket* sock, int status, const char* reason,
                          const char* content_type, const QByteArray& body)
    {
        QByteArray reply;
        reply.append("HTTP/1.1 ");
        reply.append(QByteArray::number(status));
        reply.append(' ');
        reply.append(reason);
        reply.append("\r\nContent-Type: ");
        reply.append(content_type);
        reply.append("\r\nContent-Length: ");
        reply.append(QByteArray::number(body.size()));
        reply.append("\r\nConnection: close\r\n\r\n");
        reply.append(body);
        sock->write(reply);
        sock->flush();
        sock->disconnectFromHost();
    }

    TlsConnectProxyServer* m_server = nullptr;
    QSslConfiguration m_ssl_config;
    QString m_key_host;
    QMutex* m_mutex = nullptr;
    QList<StandInFlameRequest>* m_requests = nullptr;
    std::atomic<int>* m_key_status = nullptr;
    std::atomic<bool>* m_hold_key = nullptr;
    std::atomic<int>* m_key_requests = nullptr;
    QHash<QSslSocket*, ConnState> m_conns;
};

class StandInFlameProxyThread : public QThread
{
public:
    StandInFlameProxyThread(const QSslConfiguration& ssl_config,
                            QString key_host)
        : m_ssl_config(ssl_config), m_key_host(std::move(key_host))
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
        return m_port != 0;
    }

    quint16 port() const
    {
        QMutexLocker locker(&m_mutex);
        return m_port;
    }

    void setKeyStatus(int status) noexcept
    {
        m_key_status.store(status, std::memory_order_release);
    }

    void setHoldKeyRequest(bool hold) noexcept
    {
        m_hold_key.store(hold, std::memory_order_release);
    }

    int keyRequestCount() const noexcept
    {
        return m_key_requests.load(std::memory_order_acquire);
    }

    QList<StandInFlameRequest> takeRequests()
    {
        QMutexLocker locker(&m_mutex);
        QList<StandInFlameRequest> copy = m_requests;
        m_requests.clear();
        m_key_requests.store(0, std::memory_order_release);
        return copy;
    }

protected:
    void run() override
    {
        TlsConnectProxyServer server;
        const bool ok = server.listen(QHostAddress::LocalHost, 0);
        StandInFlameProxyHandler handler(&server, m_ssl_config, m_key_host,
                                         &m_mutex, &m_requests, &m_key_status,
                                         &m_hold_key, &m_key_requests);
        {
            QMutexLocker locker(&m_mutex);
            m_port = ok ? server.serverPort() : 0;
            m_ready = true;
            m_cond.wakeAll();
        }
        if (ok)
        {
            exec();
        }
    }

private:
    QSslConfiguration m_ssl_config;
    QString m_key_host;
    mutable QMutex m_mutex;
    QWaitCondition m_cond;
    bool m_ready = false;
    quint16 m_port = 0;
    QList<StandInFlameRequest> m_requests;
    std::atomic<int> m_key_status{200};
    std::atomic<bool> m_hold_key{false};
    std::atomic<int> m_key_requests{0};
};

class ScopedDefaultSslConfig
{
public:
    explicit ScopedDefaultSslConfig(const QSslCertificate& ca_cert)
        : m_previous(QSslConfiguration::defaultConfiguration())
    {
        QSslConfiguration updated = m_previous;
        updated.addCaCertificate(ca_cert);
        QSslConfiguration::setDefaultConfiguration(updated);
    }

    ~ScopedDefaultSslConfig()
    {
        QSslConfiguration::setDefaultConfiguration(m_previous);
    }

    ScopedDefaultSslConfig(const ScopedDefaultSslConfig&) = delete;
    ScopedDefaultSslConfig& operator=(const ScopedDefaultSslConfig&) = delete;

private:
    QSslConfiguration m_previous;
};

class UpdateFlameKeyAbortDriver : public QObject
{
    Q_OBJECT

public:
    UpdateFlameKeyAbortDriver(FlameCreationTask* task,
                              StandInFlameProxyThread* proxy,
                              QEventLoop* loop, QObject* parent = nullptr)
        : QObject(parent), m_task(task), m_proxy(proxy), m_loop(loop)
    {
        connect(m_task, &Task::finished, m_loop, &QEventLoop::quit);
        connect(&m_poll_timer, &QTimer::timeout, this,
                &UpdateFlameKeyAbortDriver::onPoll);
        connect(&m_timeout_timer, &QTimer::timeout, this,
                &UpdateFlameKeyAbortDriver::onTimeout);
        m_poll_timer.setInterval(10);
        m_timeout_timer.setSingleShot(true);
        m_timeout_timer.start(10000);
        m_poll_timer.start();
    }

    bool timedOut() const noexcept
    {
        return m_timed_out;
    }

private Q_SLOTS:
    void onPoll()
    {
        if (m_aborted || !m_proxy || !m_task)
        {
            return;
        }
        if (m_proxy->keyRequestCount() >= 1)
        {
            m_aborted = true;
            m_poll_timer.stop();
            m_task->abort();
        }
    }

    void onTimeout()
    {
        m_timed_out = true;
        m_poll_timer.stop();
        if (m_task && m_task->isRunning())
        {
            m_task->abort();
        }
        if (m_loop)
        {
            m_loop->quit();
        }
    }

private:
    FlameCreationTask* m_task = nullptr;
    StandInFlameProxyThread* m_proxy = nullptr;
    QEventLoop* m_loop = nullptr;
    QTimer m_poll_timer;
    QTimer m_timeout_timer;
    bool m_aborted = false;
    bool m_timed_out = false;
};

class UpdateFlameKeyAbortCommand : public Cli::Command
{
public:
    UpdateFlameKeyAbortCommand(QString instance_id, QString staging_dir,
                               StandInFlameProxyThread* proxy, bool* ok_out,
                               QObject* parent = nullptr)
        : Command(parent),
          m_instance_id(std::move(instance_id)),
          m_staging_dir(std::move(staging_dir)),
          m_proxy(proxy),
          m_ok_out(ok_out)
    {
    }

    QString group() const override
    {
        return u"test-flame-update-abort"_s;
    }
    QString summary() const override
    {
        return u"Test aborting update-phase EnsureFlameKeyTask"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        bool ok = false;
        if (context.m_app && context.m_app->settings())
        {
            FlameCreationTask task(m_staging_dir, context.m_app->settings(),
                                   nullptr, true, u"12345"_s, u"2"_s);
            task.setName(InstanceName(u"CF Update Pack"_s, u"2.0"_s));
            task.setTargetInstanceId(m_instance_id);
            ModPlatform::ModpackInstallPolicy policy;
            policy.prompt_mode = ModPlatform::PromptMode::Headless;
            policy.fetch_curseforge_key = true;
            task.setInstallPolicy(policy);

            QEventLoop loop;
            UpdateFlameKeyAbortDriver driver(&task, m_proxy, &loop);
            task.start();
            if (task.isRunning())
            {
                loop.exec();
            }
            ok = !driver.timedOut() &&
                 task.getState() == Task::State::AbortedByUser;
        }
        if (m_ok_out)
        {
            *m_ok_out = ok;
        }
        finish(ok ? Cli::ExitCode::Success : Cli::ExitCode::GeneralFailure);
    }

private:
    QString m_instance_id;
    QString m_staging_dir;
    StandInFlameProxyThread* m_proxy = nullptr;
    bool* m_ok_out = nullptr;
};

bool loadStandInFlameTlsConfig(QSslCertificate* ca_cert_out,
                               QSslConfiguration* server_cfg_out)
{
    // Test-only self-signed CA/server cert (valid 2018-2049; Not Before
    // precedes Apple's 2019-07-01 825-day SecureTransport cutoff) with SANs for
    // cf.polymc.org, api.curseforge.com, and edge.forgecdn.net (DER base64).
    const QByteArray cert_der = QByteArray::fromBase64(QByteArrayLiteral(
        "MIIDUTCCAjmgAwIBAgIUXbmiYi1b3vElpcrQJu0lCBaktZ4wDQYJKoZIhvcNAQEL"
        "BQAwJTEjMCEGA1UEAwwaUG9seU1DIFRlc3QgTG9jYWwgU3RhbmQtSW4wHhcNMTgw"
        "MTAxMDAwMDAwWhcNNDkxMjMxMjM1OTU5WjAlMSMwIQYDVQQDDBpQb2x5TUMgVGVz"
        "dCBMb2NhbCBTdGFuZC1JbjCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEB"
        "ALOcvEccEfzwMNfXQMenyARKejdjoHVl5adOCMWF9bnEE7LYlVmRScZzlwZr1i4C"
        "DSxTHDGMwYkKWWJNy7LcrzQAYUxT8eGAMML1l1gmysoNlBeSIkb/d45a2rVqKdEO"
        "Mxle3j8+sF9BsAIpKWql+wedTgFHLm45WiTNw7WuaOZJl2gmDJMI2C5FgyQP4dEh"
        "r6Fm2StzygC8sXB3hMhKWGYDiZUMRvkvvfUKa6uUTI8tPE9A6Az42FmYo/KGWu4q"
        "O/SvOr2qF5MlC++GmJbDv2wN20aMij+HYodcToW2ckLYEcsVitCjGkdftlmcl59l"
        "JDyQTBJ6R7vaa0j8G1gVZoECAwEAAaN5MHcwDwYDVR0TAQH/BAUwAwEB/zAOBgNV"
        "HQ8BAf8EBAMCAqQwEwYDVR0lBAwwCgYIKwYBBQUHAwEwPwYDVR0RBDgwNoINY2Yu"
        "cG9seW1jLm9yZ4ISYXBpLmN1cnNlZm9yZ2UuY29tghFlZGdlLmZvcmdlY2RuLm5l"
        "dDANBgkqhkiG9w0BAQsFAAOCAQEAYb4NFqANWUP3CCJ4BMFmkLwnwuSsu4EnRXv5"
        "qEotE+eg9T3zl+q1LbVFyRcj2zsB09qNJCUIM17sNPbnrJHtNbLWqrDfuZCy0xCD"
        "vmhTKUYtav4SYptr6971OYa32rTvbfSQjlC2jyZ9R2XCshuJz9YtEN10JohEIVrR"
        "0TBqTTLX24dQ14eW8nxzex/6GBF9Y+UKoNuKg6qB3A4wS68pRgflcsoX4jjRZJm6"
        "ykoe7pQ10+ryhSQ0//0pyypdmqNW/Wt87By1dJE+o0HmkJrfCIksdzQTg5AKRUT+"
        "kTZLlrLELgR1jGNC68QvfEl5kw8Wx8Hxd+l02OEKZWJEbkLyIw=="));
    const QByteArray key_der = QByteArray::fromBase64(QByteArrayLiteral(
        "MIIEowIBAAKCAQEAs5y8RxwR/PAw19dAx6fIBEp6N2OgdWXlp04IxYX1ucQTstiV"
        "WZFJxnOXBmvWLgINLFMcMYzBiQpZYk3LstyvNABhTFPx4YAwwvWXWCbKyg2UF5Ii"
        "Rv93jlratWop0Q4zGV7ePz6wX0GwAikpaqX7B51OAUcubjlaJM3Dta5o5kmXaCYM"
        "kwjYLkWDJA/h0SGvoWbZK3PKALyxcHeEyEpYZgOJlQxG+S+99Qprq5RMjy08T0Do"
        "DPjYWZij8oZa7io79K86vaoXkyUL74aYlsO/bA3bRoyKP4dih1xOhbZyQtgRyxWK"
        "0KMaR1+2WZyXn2UkPJBMEnpHu9prSPwbWBVmgQIDAQABAoIBAAIyleEKTMzSOIVv"
        "jO8NVGamJoXxIyTSzPwQXWNjTtl0Uz1D3xO1461HHw8RozRevQAGB/dq51RNHN15"
        "Ie0Z5sDFYTJ+2saWTbCnMoyal8rgJdKT5YOi0Jx4+inMsAnLFeDN1uBanM9xjxzw"
        "/QtEbJK63FocX5ky0dUsgI7uGZAVvTnKfkKpvcbTDuBlMJWv4dQZIUIttGHqmCjH"
        "J0OdhsvW3mrSBT6voifoD+nSSMAy/OaxdFTSi9KGLWZrjrvvDVDqSSsVdwi4/JuB"
        "ck5FWNe/PMf61c6Xx03qSCmSVaUpwawZHtau1nsjz+vGGH9z/cgdL+/R1+b5pj8u"
        "jUUYccUCgYEA4MM6eXUZf8ubrDnZKmA16lYwSGKEEVLbe4/OJ/ycb5tuQP9FjvSs"
        "Ymm7A1Szc4WIvGGJh4CHnswWY24jQs64pUfxIX62E369Y7sWpsACeroBp5SGp7eN"
        "j4UIBPXcFxpzq4Obq0iuql5lyU4P4r6V5StpxB0g97VvVuqKC0xUBs0CgYEAzJMd"
        "Ib+aTNgz7xZABFLpmhOB1PaRBj8odeKVblJ7SnuIMR8PG3ildlBGiOV83uDX5Qx5"
        "JAgqvzOaPP3uZFSdeABGkDX69SXTCziq/x2/8jefU4Hm8xNgFNssyjvhYaixrUfR"
        "MUeD1DDJWAx1LlcJJu3vimCQuv1mh7ycZby5VoUCgYAnuJjW6ijtetAyKa8FXCdr"
        "GHxD7pUkcp4zQgDO9Ee5OaDMf9CNKRRl+AWC2y8zlT/K+vnRJpfRKoQyYj59Cgd7"
        "vjERGFGZNGbH/0JLiddmVQUB1q/NaBTubjYymjihJJ2YjBOwu5GSrkgSwWbxTXk0"
        "HO3+KJ+w5zGcDKsEwCKBaQKBgQCdVjf9kMM3fsDSjSZHLQ2E9qPQCqKXT1Pq9o0/"
        "ACjarA+e1+hilHONf0gAWZ+kOwFQpDs3PyDBVQq3BgWnHHzPokai+yE8Eg8yfi7l"
        "bxgFTko3i5z4LlqjL75O+6bn2TptruJxKDN3qt3v3gTx0vay/iRRJNurNOD6XFFc"
        "3b0dkQKBgCwWg+YRY8kPynJaSXU8JF3osLX9eCGML02+H4YXCUqzNno4dpgkjq0u"
        "ljHySHaWyCABtxEPkJoSpO0HBGn0Yd3pxCsl8MPTUIzzrNtgGNfOkOR88vMk56ND"
        "1t4bKEgWxBfZBEM1ajcX8yOr0kEr3Z5WOS0sVO2UHrnm/1yrghab"));

    const QSslCertificate cert(cert_der, QSsl::Der);
    const QSslKey key(key_der, QSsl::Rsa, QSsl::Der, QSsl::PrivateKey);
    if (cert.isNull() || key.isNull())
    {
        return false;
    }

    QSslConfiguration cfg = QSslConfiguration::defaultConfiguration();
    cfg.setLocalCertificate(cert);
    cfg.setPrivateKey(key);
    cfg.setPeerVerifyMode(QSslSocket::VerifyNone);
    cfg.setAllowedNextProtocols({QSslConfiguration::NextProtocolHttp1_1});
    *ca_cert_out = cert;
    *server_cfg_out = cfg;
    return true;
}
#endif

bool createSeededCurseForgeInstance(const QString& data_dir,
                                    const QString& v1_empty_zip,
                                    quint16 proxy_port, QString* id_out,
                                    QString* old_mod_out, QString* user_mod_out,
                                    QString* manifest_out)
{
    if (!QDir().mkpath(data_dir))
    {
        return false;
    }
    const QString cfg_path = FS::pathCombine(data_dir, u"polymc.cfg"_s);
    const QString cfg_text =
        u"[General]\n"
        u"FlameKeyShouldBeFetchedOnStartup=false\n"
        u"ModMetadataDisabled=true\n"
        u"ProxyType=HTTP\n"
        u"ProxyAddr=127.0.0.1\n"
        u"ProxyPort=%1\n"_s.arg(proxy_port);
    if (!writeFileWithPastMtime(cfg_path, cfg_text.toUtf8()))
    {
        return false;
    }

    QString instance_id;
    {
        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, data_dir, u"--json"_s, u"modpack"_s,
             u"import"_s, v1_empty_zip},
            nullptr);
        const QByteArray out = capture.readAll();
        instance_id =
            QJsonDocument::fromJson(out).object().value("id"_L1).toString();
        if (rc != 0 || instance_id.isEmpty())
        {
            std::fprintf(stderr,
                         "FAIL [cfUpdate/seed-import]: rc=%d out=%s\n", rc,
                         out.constData());
            return false;
        }
    }

    const QString inst_root =
        FS::pathCombine(data_dir, u"instances"_s, instance_id);
    const QString old_manifest =
        FS::pathCombine(inst_root, u"flame"_s, u"manifest.json"_s);
    const QString old_mod =
        FS::pathCombine(inst_root, u".minecraft"_s, u"mods"_s, u"oldmod.jar"_s);
    const QString user_mod = FS::pathCombine(inst_root, u".minecraft"_s,
                                             u"mods"_s, u"user_keep.jar"_s);
    const QByteArray seeded_manifest = R"({
        "minecraft": { "version": "1.20.1", "modLoaders": [] },
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "CF Update Pack",
        "version": "1.0",
        "files": [ { "projectID": 12345, "fileID": 67890, "required": true } ]
    })";
    if (!FS::write(old_manifest, seeded_manifest) ||
        !FS::write(old_mod, QByteArrayLiteral("old-mod-bytes")) ||
        !FS::write(user_mod, QByteArrayLiteral("user-mod-bytes")))
    {
        return false;
    }

    *id_out = instance_id;
    *old_mod_out = old_mod;
    *user_mod_out = user_mod;
    *manifest_out = old_manifest;
    return true;
}

bool test_modpackUpdateCurseForgeKey()
{
    if (!BuildConfig.FLAME_API_KEY.isEmpty() ||
        BuildConfig.FLAME_API_KEY_API_URL.isEmpty())
    {
        std::fprintf(stderr, "SKIP [modpackUpdateCurseForgeKey]\n");
        return true;
    }

    QTemporaryDir tmp;
    if (!tmp.isValid())
    {
        return false;
    }

    const QString v1_empty_zip =
        FS::pathCombine(tmp.path(), u"cf_v1_empty.zip"_s);
    const QString v2_empty_zip =
        FS::pathCombine(tmp.path(), u"cf_v2_empty.zip"_s);
    const QString v2_mod_zip = FS::pathCombine(tmp.path(), u"cf_v2_mod.zip"_s);

    const QByteArray v1_empty_manifest = R"({
        "minecraft": { "version": "1.20.1", "modLoaders": [] },
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "CF Update Pack",
        "version": "1.0",
        "files": []
    })";
    const QByteArray v2_empty_manifest = R"({
        "minecraft": { "version": "1.20.1", "modLoaders": [] },
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "CF Update Pack",
        "version": "2.0",
        "files": []
    })";
    const QByteArray v2_mod_manifest = R"({
        "minecraft": { "version": "1.20.1", "modLoaders": [] },
        "manifestType": "minecraftModpack",
        "manifestVersion": 1,
        "name": "CF Update Pack",
        "version": "2.0",
        "files": [ { "projectID": 54321, "fileID": 99999, "required": true } ]
    })";

    if (!createZipWithEntries(v1_empty_zip,
                              {{u"manifest.json"_s, v1_empty_manifest}}) ||
        !createZipWithEntries(v2_empty_zip,
                              {{u"manifest.json"_s, v2_empty_manifest}}) ||
        !createZipWithEntries(v2_mod_zip,
                              {{u"manifest.json"_s, v2_mod_manifest}}))
    {
        return false;
    }

    // Case A: without --fetch-curseforge-key, updating an existing CurseForge
    // instance (even when v2 has files: [], removing all mods) must exit 8
    // (UserActionNeeded), make zero HTTP requests, and preserve oldmod.jar.
    {
        TrapHttpProxyThread trap_proxy;
        if (!startListeningWithPrepApp(trap_proxy))
        {
            return false;
        }

        const QString d_a = FS::pathCombine(tmp.path(), u"case_a"_s);
        QString instance_id;
        QString old_mod;
        QString user_mod;
        QString old_manifest;
        if (!createSeededCurseForgeInstance(d_a, v1_empty_zip,
                                            trap_proxy.port(), &instance_id,
                                            &old_mod, &user_mod, &old_manifest))
        {
            trap_proxy.quit();
            trap_proxy.wait();
            return false;
        }
        trap_proxy.takeRequests();
        const QByteArray manifest_before =
            FS::read(old_manifest).valueOr(QByteArray());

        StdoutCapture capture;
        const int rc = runApp(
            {u"polymc"_s, u"-d"_s, d_a, u"--json"_s, u"modpack"_s, u"update"_s,
             instance_id, v2_empty_zip, u"--yes"_s},
            nullptr);
        const QByteArray out = capture.readAll();
        const QStringList hits = trap_proxy.takeRequests();
        trap_proxy.quit();
        trap_proxy.wait();

        const QJsonObject err_obj =
            QJsonDocument::fromJson(out).object().value("error"_L1).toObject();
        const QByteArray cfg_after =
            FS::read(FS::pathCombine(d_a, u"polymc.cfg"_s))
                .valueOr(QByteArray());
        if (rc != Cli::toInt(Cli::ExitCode::UserActionNeeded) ||
            !hits.isEmpty() ||
            err_obj.value("details"_L1).toObject().value("kind"_L1).toString() !=
                "curseforge-key-required"_L1 ||
            !err_obj.value("message"_L1).toString().contains(
                "Terms of Service"_L1) ||
            FS::read(old_mod).valueOr(QByteArray()) != "old-mod-bytes" ||
            FS::read(user_mod).valueOr(QByteArray()) != "user-mod-bytes" ||
            FS::read(old_manifest).valueOr(QByteArray()) != manifest_before ||
            cfg_after.contains("FlameKeyOverride"))
        {
            std::fprintf(stderr,
                         "FAIL [modpackUpdateCurseForgeKey/case-a]: rc=%d "
                         "hits=%zu old_mod_exists=%d out=%s\n",
                         rc, static_cast<size_t>(hits.size()),
                         QFileInfo::exists(old_mod) ? 1 : 0, out.constData());
            return false;
        }
    }

#ifndef QT_NO_SSL
    const QString key_host =
        QUrl(BuildConfig.FLAME_API_KEY_API_URL).host().toLower();
    if (QSslSocket::supportsSsl() && key_host == "cf.polymc.org"_L1)
    {
        QSslCertificate ca_cert;
        QSslConfiguration server_cfg;
        if (!loadStandInFlameTlsConfig(&ca_cert, &server_cfg))
        {
            std::fprintf(stderr,
                         "FAIL [modpackUpdateCurseForgeKey/tls-config]\n");
            return false;
        }
        ScopedDefaultSslConfig ssl_guard(ca_cert);

        StandInFlameProxyThread tls_proxy(server_cfg, key_host);
        if (!startListeningWithPrepApp(tls_proxy))
        {
            return false;
        }

        // Case B1: with --fetch-curseforge-key, a failing key fetch stops
        // startUpdate() with NetworkFailure before any api.curseforge.com call
        // and leaves oldmod.jar untouched.
        {
            tls_proxy.setKeyStatus(500);
            tls_proxy.setHoldKeyRequest(false);

            const QString d_b1 = FS::pathCombine(tmp.path(), u"case_b1"_s);
            QString instance_id;
            QString old_mod;
            QString user_mod;
            QString old_manifest;
            if (!createSeededCurseForgeInstance(
                    d_b1, v1_empty_zip, tls_proxy.port(), &instance_id,
                    &old_mod, &user_mod, &old_manifest))
            {
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
            tls_proxy.takeRequests();

            StdoutCapture capture;
            const int rc = runApp(
                {u"polymc"_s, u"-d"_s, d_b1, u"--json"_s, u"modpack"_s,
                 u"update"_s, instance_id, v2_mod_zip, u"--yes"_s,
                 u"--fetch-curseforge-key"_s},
                nullptr);
            const QByteArray out = capture.readAll();
            const QList<StandInFlameRequest> reqs = tls_proxy.takeRequests();

            bool hit_key = false;
            bool hit_cf = false;
            for (const auto& req : reqs)
            {
                if (req.host == key_host)
                {
                    hit_key = true;
                }
                else if (req.host == "api.curseforge.com"_L1)
                {
                    hit_cf = true;
                }
            }
            if (rc != Cli::toInt(Cli::ExitCode::NetworkFailure) || !hit_key ||
                hit_cf ||
                FS::read(old_mod).valueOr(QByteArray()) != "old-mod-bytes")
            {
                std::fprintf(stderr,
                             "FAIL [modpackUpdateCurseForgeKey/case-b1]: rc=%d "
                             "reqs=%zu hit_key=%d hit_cf=%d out=%s\n",
                             rc, static_cast<size_t>(reqs.size()),
                             hit_key ? 1 : 0, hit_cf ? 1 : 0, out.constData());
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
        }

        // Case B2: with --fetch-curseforge-key against local stand-in, key is
        // fetched first and only once (startCreation() does not re-fetch), old
        // mods resolve with that key and oldmod.jar is removed, newmod.jar is
        // installed, and user_keep.jar is preserved.
        {
            tls_proxy.setKeyStatus(200);
            tls_proxy.setHoldKeyRequest(false);

            const QString d_b2 = FS::pathCombine(tmp.path(), u"case_b2"_s);
            QString instance_id;
            QString old_mod;
            QString user_mod;
            QString old_manifest;
            if (!createSeededCurseForgeInstance(
                    d_b2, v1_empty_zip, tls_proxy.port(), &instance_id,
                    &old_mod, &user_mod, &old_manifest))
            {
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
            tls_proxy.takeRequests();

            StdoutCapture capture;
            const int rc = runApp(
                {u"polymc"_s, u"-d"_s, d_b2, u"--json"_s, u"modpack"_s,
                 u"update"_s, instance_id, v2_mod_zip, u"--yes"_s,
                 u"--fetch-curseforge-key"_s},
                nullptr);
            const QByteArray out = capture.readAll();
            const QList<StandInFlameRequest> reqs = tls_proxy.takeRequests();
            const QJsonObject obj = QJsonDocument::fromJson(out).object();
            const QString new_mod = FS::pathCombine(
                FS::pathCombine(d_b2, u"instances"_s, instance_id),
                u".minecraft"_s, u"mods"_s, u"newmod.jar"_s);
            const QByteArray cfg_after =
                FS::read(FS::pathCombine(d_b2, u"polymc.cfg"_s))
                    .valueOr(QByteArray());

            int key_fetches = 0;
            int cf_requests = 0;
            bool all_cf_had_key = true;
            for (const auto& req : reqs)
            {
                if (req.host == key_host)
                {
                    ++key_fetches;
                }
                else if (req.host == "api.curseforge.com"_L1)
                {
                    ++cf_requests;
                    if (req.api_key != "standin-cf-key"_L1)
                    {
                        all_cf_had_key = false;
                    }
                }
            }
            const bool first_is_key =
                !reqs.isEmpty() && reqs.at(0).host == key_host;

            if (rc != 0 || !obj.value("updated"_L1).toBool() || !first_is_key ||
                key_fetches != 1 || cf_requests < 2 || !all_cf_had_key ||
                QFileInfo::exists(old_mod) ||
                FS::read(new_mod).valueOr(QByteArray()) != "new-mod-bytes" ||
                FS::read(user_mod).valueOr(QByteArray()) != "user-mod-bytes" ||
                !cfg_after.contains("FlameKeyOverride=standin-cf-key") ||
                !cfg_after.contains("FlameKeyShouldBeFetchedOnStartup=false"))
            {
                std::fprintf(
                    stderr,
                    "FAIL [modpackUpdateCurseForgeKey/case-b2]: rc=%d "
                    "first_is_key=%d key_fetches=%d cf_requests=%d "
                    "all_cf_had_key=%d old_exists=%d new_exists=%d out=%s\n",
                    rc, first_is_key ? 1 : 0, key_fetches, cf_requests,
                    all_cf_had_key ? 1 : 0, QFileInfo::exists(old_mod) ? 1 : 0,
                    QFileInfo::exists(new_mod) ? 1 : 0, out.constData());
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
        }

        // Case B3: aborting FlameCreationTask during update-phase
        // EnsureFlameKeyTask cancels cleanly with zero api.curseforge.com hits.
        {
            tls_proxy.setKeyStatus(200);
            tls_proxy.setHoldKeyRequest(true);

            const QString d_b3 = FS::pathCombine(tmp.path(), u"case_b3"_s);
            QString instance_id;
            QString old_mod;
            QString user_mod;
            QString old_manifest;
            if (!createSeededCurseForgeInstance(
                    d_b3, v1_empty_zip, tls_proxy.port(), &instance_id,
                    &old_mod, &user_mod, &old_manifest))
            {
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
            const QString staging_b3 =
                FS::pathCombine(tmp.path(), u"staging_b3"_s);
            if (!FS::write(FS::pathCombine(staging_b3, u"manifest.json"_s),
                           v2_empty_manifest))
            {
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
            tls_proxy.takeRequests();

            bool abort_ok = false;
            auto reg = std::make_unique<Cli::Registry>();
            reg->add(std::make_unique<UpdateFlameKeyAbortCommand>(
                instance_id, staging_b3, &tls_proxy, &abort_ok));
            const int rc = runApp(
                {u"polymc"_s, u"-d"_s, d_b3, u"test-flame-update-abort"_s},
                std::move(reg));
            const QList<StandInFlameRequest> reqs = tls_proxy.takeRequests();

            bool hit_cf = false;
            for (const auto& req : reqs)
            {
                if (req.host == "api.curseforge.com"_L1)
                {
                    hit_cf = true;
                }
            }
            if (rc != 0 || !abort_ok || hit_cf ||
                FS::read(old_mod).valueOr(QByteArray()) != "old-mod-bytes")
            {
                std::fprintf(stderr,
                             "FAIL [modpackUpdateCurseForgeKey/case-b3]: rc=%d "
                             "abort_ok=%d hit_cf=%d reqs=%zu\n",
                             rc, abort_ok ? 1 : 0, hit_cf ? 1 : 0,
                             static_cast<size_t>(reqs.size()));
                tls_proxy.quit();
                tls_proxy.wait();
                return false;
            }
        }

        tls_proxy.quit();
        tls_proxy.wait();
    }
#endif

    QNetworkProxy::setApplicationProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    std::fprintf(stderr, "PASS [modpackUpdateCurseForgeKey]\n");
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
    if (!test_modpackCurseForgeKeyConsent())
    {
        ++failures;
    }
    if (!test_legacyImportForwardsWhenRunning())
    {
        ++failures;
    }
    if (!test_modpackImportCleansStaleStaging())
    {
        ++failures;
    }
    if (!test_modpackUpdateOfflineAndFailureSafety())
    {
        ++failures;
    }
    if (!test_legacyImportActionRequiredHint())
    {
        ++failures;
    }
#ifndef Q_OS_WIN
    if (!test_modpackImportInterruptCleansStaging())
    {
        ++failures;
    }
#endif
    if (!test_headlessExistingInstanceNeverUpdated())
    {
        ++failures;
    }
    if (!test_ensureFlameKeyTask())
    {
        ++failures;
    }
    if (!test_headlessCreationPrompts())
    {
        ++failures;
    }
    if (!test_solderUnpackCancel())
    {
        ++failures;
    }
#ifndef Q_OS_WIN
    if (!test_modpackUpdateUnpackAndMergeInterrupt())
    {
        ++failures;
    }
#endif
    if (!test_modpackUpdateCurseForgeKey())
    {
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}

#include "CliApp_test.moc"
