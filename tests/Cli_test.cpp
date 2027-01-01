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

#include <QBuffer>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcessEnvironment>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <LocalPeer.h>

#include "InstanceList.h"
#include "cli/Command.h"
#include "cli/ExitCode.h"
#include "cli/InfoCommand.h"
#include "cli/InstanceLookup.h"
#include "cli/InterruptWatcher.h"
#include "cli/Output.h"
#include "cli/Parser.h"
#include "cli/Registry.h"
#include "java/JavaUtils.h"
#include "settings/SettingsObject.h"

#include <csignal>
#include <memory>

#ifndef Q_OS_WIN
#include <signal.h>
#endif

using namespace Qt::StringLiterals;

namespace
{

class WidgetListCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit WidgetListCommand(QObject* parent = nullptr) : Command(parent)
    {
    }

    QString group() const override
    {
        return u"widget"_s;
    }

    QString action() const override
    {
        return u"list"_s;
    }

    QString summary() const override
    {
        return u"List all widgets"_s;
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        finish(Cli::ExitCode::Success);
    }
};

class WidgetAddCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit WidgetAddCommand(QObject* parent = nullptr) : Command(parent)
    {
    }

    QString group() const override
    {
        return u"widget"_s;
    }

    QString action() const override
    {
        return u"add"_s;
    }

    QString summary() const override
    {
        return u"Add a widget"_s;
    }

    QList<Cli::ArgSpec> arguments() const override
    {
        return {
            {u"name"_s, u"Widget name"_s, true, false},
            {u"extra"_s, u"Extra items"_s, false, true},
        };
    }

    QList<Cli::OptionSpec> options() const override
    {
        return {
            {u"loader"_s, u'l', u"name"_s, u"Loader name"_s, false},
            {u"tag"_s, u't', u"tag"_s, u"Repeatable tag"_s, true},
            {u"force"_s, u'f', QString(), u"Force overwrite"_s, false},
            {u"version"_s, u'v', u"ver"_s, u"Widget version"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        finish(Cli::ExitCode::Success);
    }
};

class AsyncFailCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit AsyncFailCommand(QObject* parent = nullptr) : Command(parent)
    {
    }

    QString group() const override
    {
        return u"async"_s;
    }

    QString summary() const override
    {
        return u"Async test command"_s;
    }

    bool changesData() const noexcept override
    {
        return false;
    }

    void start(const Cli::Context& context) override
    {
        m_output = context.m_output;
        QTimer::singleShot(10, this, &AsyncFailCommand::onDone);
    }

private Q_SLOTS:
    void onDone()
    {
        if (m_output)
        {
            m_output->writeError(Cli::ExitCode::NetworkFailure,
                                 u"Connection timed out"_s);
        }
        finish(Cli::ExitCode::NetworkFailure);
        // Second call must be ignored.
        finish(Cli::ExitCode::Success);
    }

private:
    Cli::Output* m_output = nullptr;
};

class WidgetOverrideCommand : public Cli::Command
{
    Q_OBJECT

public:
    explicit WidgetOverrideCommand(QObject* parent = nullptr) : Command(parent)
    {
    }

    QString group() const override
    {
        return u"widget"_s;
    }

    QString action() const override
    {
        return u"override"_s;
    }

    QString summary() const override
    {
        return u"Command overriding -d and --version/-v"_s;
    }

    QList<Cli::ArgSpec> arguments() const override
    {
        return {
            {u"name"_s, u"Widget name"_s, true, false},
        };
    }

    QList<Cli::OptionSpec> options() const override
    {
        return {
            {u"description"_s, u'd', u"text"_s, u"Description text"_s, false},
            {u"version"_s, u'v', u"ver"_s, u"Item version"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Cli::Context& context) override
    {
        Q_UNUSED(context);
        finish(Cli::ExitCode::Success);
    }
};

void populateTestRegistry(Cli::Registry& registry)
{
    Cli::registerInfoCommand(registry);
    registry.addGroup(u"widget"_s, u"Manage test widgets"_s);
    registry.add(std::make_unique<WidgetListCommand>());
    registry.add(std::make_unique<WidgetAddCommand>());
    registry.add(std::make_unique<WidgetOverrideCommand>());
}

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

#ifndef Q_OS_WIN
volatile sig_atomic_t g_prev_sig_received = 0;

void testPrevSignalHandler(int sig) noexcept
{
    g_prev_sig_received = sig;
}

class SignalRaiser : public QObject
{
    Q_OBJECT

public:
    explicit SignalRaiser(int sig, QObject* parent = nullptr)
        : QObject(parent), m_sig(sig)
    {
    }

public Q_SLOTS:
    void raiseSignal()
    {
        std::raise(m_sig);
    }

private:
    int m_sig = 0;
};
#endif

bool createFakeInstance(const QString& instances_dir, const QString& id,
                        const QString& name)
{
    const QString dir = QDir(instances_dir).filePath(id);
    if (!QDir().mkpath(dir))
    {
        return false;
    }
    QFile cfg(QDir(dir).filePath(u"instance.cfg"_s));
    if (!cfg.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        return false;
    }
    const QByteArray text =
        "InstanceType=OneSix\nname=" + name.toUtf8() + "\n";
    return cfg.write(text) == text.size();
}

}  // namespace

class PeerRequestCollector : public QObject
{
    Q_OBJECT

public:
    explicit PeerRequestCollector(QObject* parent = nullptr) : QObject(parent)
    {
    }

    const QList<QByteArray>& messages() const noexcept
    {
        return m_messages;
    }

public Q_SLOTS:
    void onRequest(const QByteArray& message, QByteArray* /*reply*/)
    {
        m_messages.append(message);
    }

private:
    QList<QByteArray> m_messages;
};

class CliTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void test_exitCodes()
    {
        QCOMPARE(Cli::toInt(Cli::ExitCode::Success), 0);
        QCOMPARE(Cli::toInt(Cli::ExitCode::GeneralFailure), 1);
        QCOMPARE(Cli::toInt(Cli::ExitCode::UsageError), 2);
        QCOMPARE(Cli::toInt(Cli::ExitCode::NotFound), 3);
        QCOMPARE(Cli::toInt(Cli::ExitCode::NetworkFailure), 4);
        QCOMPARE(Cli::toInt(Cli::ExitCode::LaunchFailure), 5);
        QCOMPARE(Cli::toInt(Cli::ExitCode::AuthFailure), 6);
        QCOMPARE(Cli::toInt(Cli::ExitCode::AlreadyRunning), 7);
        QCOMPARE(Cli::toInt(Cli::ExitCode::UserActionNeeded), 8);

        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::Success), "ok"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::GeneralFailure),
                 "general-failure"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::UsageError),
                 "usage-error"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::NotFound), "not-found"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::NetworkFailure),
                 "network-failure"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::LaunchFailure),
                 "launch-failure"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::AuthFailure),
                 "auth-failure"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::AlreadyRunning),
                 "already-running"_L1);
        QCOMPARE(Cli::exitCodeName(Cli::ExitCode::UserActionNeeded),
                 "user-action-needed"_L1);
    }

    void test_outputPlainAndQuiet()
    {
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));

            Cli::Output output(false, false, &out, &err);
            output.writeLine(u"hello"_s);
            output.writeStatus(u"working..."_s);
            output.writeError(Cli::ExitCode::GeneralFailure, u"boom"_s);

            QCOMPARE(out.data(), QByteArray("hello\n"));
            QCOMPARE(err.data(), QByteArray("working...\nboom\n"));
        }

        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));

            Cli::Output output(false, true, &out, &err);
            output.writeLine(u"suppressed"_s);
            output.writeText(u"also suppressed"_s);
            output.writeStatus(u"status suppressed"_s);
            output.writeError(Cli::ExitCode::NotFound, u"missing item"_s);

            QVERIFY(out.data().isEmpty());
            QCOMPARE(err.data(), QByteArray("missing item\n"));
        }
    }

    void test_outputJsonSuccessAndError()
    {
        // JSON success (and plain text suppressed, hasJsonOutput set)
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));

            Cli::Output output(true, false, &out, &err);
            output.writeLine(u"ignored plain text"_s);
            output.writeStatus(u"log line"_s);
            QVERIFY(!output.hasJsonOutput());
            QVERIFY(!output.lastErrorCode().has_value());

            QJsonObject payload;
            payload.insert(u"ok"_s, true);
            payload.insert(u"count"_s, 2);
            output.writeJson(payload);
            QVERIFY(output.hasJsonOutput());

            QJsonParseError parse_err;
            const QJsonDocument doc =
                QJsonDocument::fromJson(out.data(), &parse_err);
            QCOMPARE(parse_err.error, QJsonParseError::NoError);
            QVERIFY(doc.isObject());
            QCOMPARE(doc.object().value("ok"_L1).toBool(), true);
            QCOMPARE(doc.object().value("count"_L1).toInt(), 2);
            QCOMPARE(err.data(), QByteArray("log line\n"));
        }

        // JSON error shape and lastErrorCode
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));

            Cli::Output output(true, false, &out, &err);
            output.writeError(Cli::ExitCode::NotFound,
                              u"Instance 'demo' not found."_s);
            QVERIFY(output.hasJsonOutput());
            QCOMPARE(output.lastErrorCode(),
                     std::optional<Cli::ExitCode>(Cli::ExitCode::NotFound));

            QJsonParseError parse_err;
            const QJsonDocument doc =
                QJsonDocument::fromJson(out.data(), &parse_err);
            QCOMPARE(parse_err.error, QJsonParseError::NoError);
            QVERIFY(doc.isObject());
            const QJsonObject err_obj =
                doc.object().value("error"_L1).toObject();
            QCOMPARE(err_obj.value("code"_L1).toString(), u"not-found"_s);
            QCOMPARE(err_obj.value("exitCode"_L1).toInt(), 3);
            QCOMPARE(err_obj.value("message"_L1).toString(),
                     u"Instance 'demo' not found."_s);
            QVERIFY(!err_obj.contains("details"_L1));
            QCOMPARE(err.data(), QByteArray("Instance 'demo' not found.\n"));
        }

        // JSON + quiet still emits JSON result and suppresses status logs
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));

            Cli::Output output(true, true, &out, &err);
            output.writeStatus(u"hidden status"_s);
            QJsonObject payload;
            payload.insert(u"quietJson"_s, true);
            output.writeJson(payload);

            QJsonParseError parse_err;
            const QJsonDocument doc =
                QJsonDocument::fromJson(out.data(), &parse_err);
            QCOMPARE(parse_err.error, QJsonParseError::NoError);
            QCOMPARE(doc.object().value("quietJson"_L1).toBool(), true);
            QVERIFY(err.data().isEmpty());
        }
    }

    void test_parseGuiAndLegacyOptions()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        {
            const auto res = Cli::Parser::parse({u"polymc"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QVERIFY(res.m_dir.isEmpty());
            QVERIFY(!res.m_json);
            QVERIFY(!res.m_quiet);
        }

        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d"_s, u"/tmp/pmc"_s, u"-l"_s, u"myinst"_s,
                 u"-s"_s, u"play.example.com"_s, u"-a"_s, u"Steve"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QCOMPARE(res.m_dir, u"/tmp/pmc"_s);
            QCOMPARE(res.m_launch_instance, u"myinst"_s);
            QCOMPARE(res.m_server, u"play.example.com"_s);
            QCOMPARE(res.m_profile, u"Steve"_s);
        }

        // Short options with '=' drop one '=' (matching QCommandLineParser)
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d=/tmp/pmc"_s, u"-l=myinst"_s,
                 u"-s=play.example.com"_s, u"-a=Steve"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QCOMPARE(res.m_dir, u"/tmp/pmc"_s);
            QCOMPARE(res.m_launch_instance, u"myinst"_s);
            QCOMPARE(res.m_server, u"play.example.com"_s);
            QCOMPARE(res.m_profile, u"Steve"_s);
        }

        // Only a single '=' is stripped after a short option
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d==/tmp/pmc"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QCOMPARE(res.m_dir, u"=/tmp/pmc"_s);
        }

        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s, u"alpha"_s,
                 u"-l=fabric"_s, u"-v"_s, u"1.21.4"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_command_args.optionValue(u"loader"_s), u"fabric"_s);
            QCOMPARE(res.m_command_args.optionValue(u"version"_s), u"1.21.4"_s);
        }

        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s, u"alpha"_s,
                 u"--version"_s, u"1.21.4"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_command_args.optionValue(u"version"_s), u"1.21.4"_s);
        }

        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--import=/tmp/pack.zip"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QCOMPARE(res.m_import_path, u"/tmp/pack.zip"_s);
        }

        // --server / --profile without --launch are usage errors
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--server"_s, u"play.example.com"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--profile"_s, u"Steve"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Cannot mix legacy --launch with a CLI command
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-l"_s, u"myinst"_s, u"info"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
    }

    void test_parseGlobalOptionsBeforeAndAfter()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        // Global options before standalone command
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--json"_s, u"-d"_s, u"/data"_s, u"-q"_s,
                 u"info"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command != nullptr);
            QCOMPARE(res.m_command->group(), u"info"_s);
            QCOMPARE(res.m_dir, u"/data"_s);
            QVERIFY(res.m_json);
            QVERIFY(res.m_quiet);
        }

        // Global options after standalone command
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"info"_s, u"--dir=/data2"_s, u"--json"_s,
                 u"--quiet"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command != nullptr);
            QCOMPARE(res.m_command->group(), u"info"_s);
            QCOMPARE(res.m_dir, u"/data2"_s);
            QVERIFY(res.m_json);
            QVERIFY(res.m_quiet);
        }

        // Global options between group and action, and after action
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"--json"_s, u"list"_s, u"-d"_s,
                 u"/data3"_s, u"--quiet"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command != nullptr);
            QCOMPARE(res.m_command->fullName(), u"widget list"_s);
            QCOMPARE(res.m_dir, u"/data3"_s);
            QVERIFY(res.m_json);
            QVERIFY(res.m_quiet);
        }

        // Command options (-l does not collide with legacy --launch),
        // repeatable options, combined short flags, and `--` separator
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s, u"alpha"_s, u"-l"_s,
                 u"fabric"_s, u"--tag"_s, u"one"_s, u"--tag=two"_s, u"-qf"_s,
                 u"--json"_s, u"--"_s, u"--not-a-flag"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command != nullptr);
            QCOMPARE(res.m_command->fullName(), u"widget add"_s);
            QVERIFY(res.m_json);
            QVERIFY(res.m_quiet);
            QCOMPARE(res.m_command_args.m_positional,
                     QStringList({u"alpha"_s, u"--not-a-flag"_s}));
            QCOMPARE(res.m_command_args.optionValue(u"loader"_s), u"fabric"_s);
            QCOMPARE(res.m_command_args.optionValues(u"tag"_s),
                     QStringList({u"one"_s, u"two"_s}));
            QVERIFY(res.m_command_args.hasOption(u"force"_s));
        }

        // Finding 5: global -d, --version, -v BEFORE a command that defines its
        // own -d / --version / -v must remain global options, not be swallowed.
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d"_s, u"/data"_s, u"widget"_s, u"override"_s,
                 u"foo"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_dir, u"/data"_s);
            QVERIFY(!res.m_command_args.hasOption(u"description"_s));
            QCOMPARE(res.m_command_args.m_positional, QStringList({u"foo"_s}));
        }

        // Global -d before command AND command's own -d after action
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d"_s, u"/data"_s, u"widget"_s, u"override"_s,
                 u"foo"_s, u"-d"_s, u"note"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_dir, u"/data"_s);
            QCOMPARE(res.m_command_args.optionValue(u"description"_s),
                     u"note"_s);
        }

        // Global --version and -v before a command that overrides --version/-v
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--version"_s, u"widget"_s, u"override"_s,
                 u"foo"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Version);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--version"_s, u"widget"_s, u"override"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Version);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-v"_s, u"widget"_s, u"override"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Version);
        }

        // Command's own --version and -v after action still bind to the command
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"override"_s, u"foo"_s,
                 u"--version"_s, u"1.21.4"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_command_args.optionValue(u"version"_s), u"1.21.4"_s);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"override"_s, u"foo"_s, u"-v"_s,
                 u"1.21.4"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QCOMPARE(res.m_command_args.optionValue(u"version"_s), u"1.21.4"_s);
        }
    }

    void test_parseEmptyDirWithCommand()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        // Empty -d "" without a command keeps old GUI behavior
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d"_s, QString()}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Gui);
            QVERIFY(res.m_dir.isEmpty());
        }

        // Empty -d "" with a command is a usage error (exit 2), before or after
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"-d"_s, QString(), u"info"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"info"_s, u"-d"_s, QString()}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"-d"_s, QString(), u"override"_s,
                 u"foo"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"override"_s, u"foo"_s,
                 u"--dir"_s, QString()},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Command's own -d "" is NOT global --dir and stays allowed
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"override"_s, u"foo"_s, u"-d"_s,
                 QString()},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_command_args.hasOption(u"description"_s));
            QCOMPARE(res.m_command_args.optionValue(u"description"_s),
                     QString());
        }
    }

    void test_parseErrors()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        // Unknown group, with --json appearing after the bad token
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"nope"_s, u"--json"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_json);
            QVERIFY(res.m_message.contains("nope"_L1));
        }

        // Missing action for group
        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"widget"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_message.contains("widget"_L1));
        }

        // Unknown action
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"nope"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_message.contains("nope"_L1));
        }

        // Unknown global option
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"--unknown"_s, u"--json"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_json);
        }

        // Unknown command option
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"info"_s, u"--unknown"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Missing value for option
        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"--dir"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s, u"foo"_s, u"-l"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Value given to boolean flag
        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"--json=true"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Missing required positional argument
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_message.contains("name"_L1));
        }

        // Unexpected extra positional argument
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"info"_s, u"extra"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
            QVERIFY(res.m_message.contains("extra"_L1));
        }
    }

    void test_parseHelpAndVersion()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"--help"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Help);
            QVERIFY(res.m_message.contains("\nOptions:\n"_L1));
            QVERIFY(res.m_message.contains("--json"_L1));
            QVERIFY(res.m_message.contains("-q, --quiet"_L1));
            QVERIFY(res.m_message.contains("info"_L1));
            QVERIFY(res.m_message.contains("widget"_L1));
        }

        // Group help lists actions
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"--help"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Help);
            QVERIFY(res.m_message.contains("list"_L1));
            QVERIFY(res.m_message.contains("add"_L1));
        }

        // Command help works even when required arguments are omitted
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"widget"_s, u"add"_s, u"--help"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Help);
            QVERIFY(res.m_message.contains("<name>"_L1));
            QVERIFY(res.m_message.contains("--loader"_L1));
        }

        // Unknown group with --help is still a usage error
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"nope"_s, u"--help"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"--help-all"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Help);
            QVERIFY(res.m_message.contains("\nOptions:\n"_L1));
        }

        {
            const auto res =
                Cli::Parser::parse({u"polymc"_s, u"--version"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Version);
            QVERIFY(!res.m_message.isEmpty());
        }
    }

    void test_wantsOffscreenPlatform()
    {
        Cli::Registry registry;
        populateTestRegistry(registry);

        char arg_prog[] = "polymc";
        char arg_plat[] = "-platform";
        char arg_wayland[] = "wayland";
        char arg_plugin[] = "-plugin";
        char arg_plugin_val[] = "evdevkeyboard";
        char arg_testability[] = "-testability";
        char arg_qdevel[] = "-qdevel";
        char arg_qdebug[] = "-qdebug";
        char arg_dir[] = "-d";
        char arg_path[] = "/tmp/pmc";
        char arg_info[] = "info";
        char arg_help[] = "--help";
        char arg_bad[] = "--bogus";

        char* gui_argv[] = {arg_prog, arg_plat, arg_wayland, arg_dir, arg_path};
        QVERIFY(!Cli::wantsOffscreenPlatform(5, gui_argv, registry));

        char* qt_plugin_argv[] = {arg_prog, arg_plugin, arg_plugin_val};
        QVERIFY(!Cli::wantsOffscreenPlatform(3, qt_plugin_argv, registry));

        char* qt_flags_argv[] = {arg_prog, arg_testability, arg_qdevel,
                                 arg_qdebug};
        QVERIFY(!Cli::wantsOffscreenPlatform(4, qt_flags_argv, registry));

        char* cmd_argv[] = {arg_prog, arg_dir, arg_path, arg_info};
        QVERIFY(Cli::wantsOffscreenPlatform(4, cmd_argv, registry));

        char* help_argv[] = {arg_prog, arg_help};
        QVERIFY(Cli::wantsOffscreenPlatform(2, help_argv, registry));

        char* bad_argv[] = {arg_prog, arg_bad};
        QVERIFY(Cli::wantsOffscreenPlatform(2, bad_argv, registry));
    }

    void test_infoCommandExecution()
    {
        // JSON mode
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));
            Cli::Output output(true, false, &out, &err);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_data_dir = u"/tmp/test-data"_s;
            ctx.m_other_instance_running = true;

            Cli::InfoCommand cmd;
            QSignalSpy spy(&cmd, &Cli::Command::finished);
            cmd.start(ctx);

            QCOMPARE(spy.count(), 1);
            QCOMPARE(spy.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::Success);
            QVERIFY(err.data().isEmpty());

            QJsonParseError parse_err;
            const QJsonDocument doc =
                QJsonDocument::fromJson(out.data(), &parse_err);
            QCOMPARE(parse_err.error, QJsonParseError::NoError);
            const QJsonObject obj = doc.object();
            QVERIFY(!obj.value("version"_L1).toString().isEmpty());
            QVERIFY(!obj.value("buildPlatform"_L1).toString().isEmpty());
            QCOMPARE(obj.value("dataDir"_L1).toString(), u"/tmp/test-data"_s);
            QCOMPARE(obj.value("running"_L1).toBool(), true);
        }

        // Plain text mode
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));
            Cli::Output output(false, false, &out, &err);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_data_dir = u"/tmp/test-data"_s;
            ctx.m_other_instance_running = false;

            Cli::InfoCommand cmd;
            cmd.start(ctx);

            const QString text = QString::fromUtf8(out.data());
            QVERIFY(text.contains("/tmp/test-data"_L1));
            QVERIFY(text.contains("no"_L1));
            QVERIFY(err.data().isEmpty());
        }

        // Quiet text mode
        {
            QBuffer out;
            QBuffer err;
            QVERIFY(out.open(QIODevice::WriteOnly));
            QVERIFY(err.open(QIODevice::WriteOnly));
            Cli::Output output(false, true, &out, &err);

            Cli::Context ctx;
            ctx.m_output = &output;
            ctx.m_data_dir = u"/tmp/test-data"_s;

            Cli::InfoCommand cmd;
            cmd.start(ctx);

            QVERIFY(out.data().isEmpty());
            QVERIFY(err.data().isEmpty());
        }
    }

    void test_asyncCommandExecution()
    {
        QBuffer out;
        QBuffer err;
        QVERIFY(out.open(QIODevice::WriteOnly));
        QVERIFY(err.open(QIODevice::WriteOnly));
        Cli::Output output(true, false, &out, &err);

        Cli::Context ctx;
        ctx.m_output = &output;

        AsyncFailCommand cmd;
        QSignalSpy spy(&cmd, &Cli::Command::finished);
        QEventLoop loop;
        connect(&cmd, &Cli::Command::finished, &loop, &QEventLoop::quit);

        cmd.start(ctx);
        QCOMPARE(spy.count(), 0);
        loop.exec();

        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.at(0).at(0).value<Cli::ExitCode>(),
                 Cli::ExitCode::NetworkFailure);

        const QJsonDocument doc = QJsonDocument::fromJson(out.data());
        const QJsonObject err_obj = doc.object().value("error"_L1).toObject();
        QCOMPARE(err_obj.value("code"_L1).toString(), u"network-failure"_s);
        QCOMPARE(err_obj.value("exitCode"_L1).toInt(), 4);
    }

    void test_localPeerModes()
    {
        const QString unique_id =
            u"cli-test-%1"_s.arg(QCoreApplication::applicationPid());
        const ApplicationId app_id = ApplicationId::fromCustomId(unique_id);

        // Fresh peer: nobody running
        {
            LocalPeer probe(nullptr, app_id);
            QVERIFY(!probe.isOtherInstanceRunning());
        }

        // Server peer (GUI): probe reports running, lock fails, direct send works
        {
            LocalPeer server_peer(nullptr, app_id);
            QVERIFY(!server_peer.isClient());

            PeerRequestCollector collector;
            connect(&server_peer, &LocalPeer::requestReceived, &collector,
                    &PeerRequestCollector::onRequest);

            LocalPeer cli_peer(nullptr, app_id);
            QVERIFY(cli_peer.isOtherInstanceRunning());
            QVERIFY(!cli_peer.tryAcquireLock());

            const QByteArray payload("{\"command\":\"activate\",\"args\":{}}");
            PeerSenderThread sender(app_id, payload, 2000);
            sender.start();
            QTRY_VERIFY_WITH_TIMEOUT(sender.isFinished(), 3000);
            QVERIFY(sender.wait());
            QVERIFY(sender.sent());
            QTRY_COMPARE_WITH_TIMEOUT(collector.messages().size(), 1, 1000);
            QCOMPARE(collector.messages().at(0), payload);
        }

        // Lock-only peer (mutating headless CLI): probe reports running,
        // lock fails, direct send returns false (does not swallow messages)
        {
            LocalPeer mutating_cli(nullptr, app_id);
            QVERIFY(mutating_cli.tryAcquireLock());

            LocalPeer second_peer(nullptr, app_id);
            QVERIFY(second_peer.isOtherInstanceRunning());
            QVERIFY(!second_peer.tryAcquireLock());
            QCOMPARE(second_peer.sendMessageWithStatus(
                         QByteArray("{\"command\":\"activate\",\"args\":{}}"),
                         200),
                     LocalPeer::SendStatus::NoListener);
        }

        // After lock-only peer exits, a new GUI server can claim cleanly
        {
            LocalPeer gui_peer(nullptr, app_id);
            QVERIFY(!gui_peer.isOtherInstanceRunning());
            QVERIFY(!gui_peer.isClient());
        }
    }

    void test_instanceLookup()
    {
        QTemporaryDir temp;
        QVERIFY(temp.isValid());
        const QString inst_dir = QDir(temp.path()).filePath(u"instances"_s);
        QVERIFY(createFakeInstance(inst_dir, u"alpha"_s, u"Shared Name"_s));
        QVERIFY(createFakeInstance(inst_dir, u"beta"_s, u"Shared Name"_s));
        QVERIFY(createFakeInstance(inst_dir, u"gamma"_s, u"Unique Name"_s));
        QVERIFY(createFakeInstance(inst_dir, u"same"_s, u"same"_s));
        QVERIFY(createFakeInstance(inst_dir, u"collide-id"_s, u"Other"_s));
        QVERIFY(createFakeInstance(inst_dir, u"other-id"_s, u"collide-id"_s));

        auto settings = std::make_shared<SettingsObject>(
            QDir(temp.path()).filePath(u"polymc.cfg"_s));
        settings->setReadOnly(true);
        InstanceList list(settings, inst_dir, nullptr, true);
        QCOMPARE(list.loadList(), InstanceList::NoError);
        QCOMPARE(list.count(), 6);

        // Null list -> GeneralFailure (1)
        {
            const auto res = Cli::resolveInstance(nullptr, u"alpha");
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::GeneralFailure);
        }

        // Invalid / empty / control chars -> UsageError (2)
        for (const QString& bad : {u""_s, u"   "_s, u"bad\nname"_s})
        {
            const auto res = Cli::resolveInstance(&list, bad);
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::UsageError);
        }

        // Unique ID match
        {
            const auto res = Cli::resolveInstance(&list, u"alpha");
            QVERIFY(res.hasValue());
            QCOMPARE(res.value()->id(), u"alpha"_s);
        }

        // Unique display name match
        {
            const auto res = Cli::resolveInstance(&list, u"Unique Name");
            QVERIFY(res.hasValue());
            QCOMPARE(res.value()->id(), u"gamma"_s);
        }

        // Instance whose ID equals its own display name is NOT ambiguous
        {
            const auto res = Cli::resolveInstance(&list, u"same");
            QVERIFY(res.hasValue());
            QCOMPARE(res.value()->id(), u"same"_s);
        }

        // Duplicate display name -> Ambiguous (UsageError 2) listing all IDs
        {
            const auto res = Cli::resolveInstance(&list, u"Shared Name");
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::UsageError);
            QCOMPARE(res.error().m_matching_ids,
                     QStringList({u"alpha"_s, u"beta"_s}));
            QVERIFY(res.error().m_message.contains("alpha"_L1));
            QVERIFY(res.error().m_message.contains("beta"_L1));
            QVERIFY(res.error().m_message.contains("id:<ID>"_L1));
        }

        // One instance's ID matches another instance's display name -> Ambiguous
        {
            const auto res = Cli::resolveInstance(&list, u"collide-id");
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::UsageError);
            QCOMPARE(res.error().m_matching_ids,
                     QStringList({u"collide-id"_s, u"other-id"_s}));
            QVERIFY(res.error().m_message.contains("collide-id"_L1));
            QVERIFY(res.error().m_message.contains("other-id"_L1));
            QVERIFY(res.error().m_message.contains("id:<ID>"_L1));
        }

        // Exact id:<ID> selector disambiguates ID-vs-name collisions and only
        // matches IDs (never display names)
        {
            const auto res = Cli::resolveInstance(&list, u"id:collide-id");
            QVERIFY(res.hasValue());
            QCOMPARE(res.value()->id(), u"collide-id"_s);
        }
        {
            const auto res = Cli::resolveInstance(&list, u"id:Unique Name");
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::NotFound);
        }
        for (const QString& bad_id : {u"id:"_s, u"id:   "_s, u"id:bad\nid"_s})
        {
            const auto res = Cli::resolveInstance(&list, bad_id);
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::UsageError);
        }

        // Not found -> NotFound (3)
        {
            const auto res = Cli::resolveInstance(&list, u"missing");
            QVERIFY(!res.hasValue());
            QCOMPARE(res.error().m_code, Cli::ExitCode::NotFound);
            QVERIFY(res.error().m_message.contains("missing"_L1));
        }
    }

    void test_interruptWatcher()
    {
        // Idempotency, exclusivity, and uninstall/reinstall
        {
            Cli::InterruptWatcher first;
            QVERIFY(first.install());
            QVERIFY(first.install());

            Cli::InterruptWatcher second;
            QVERIFY(!second.install());

            first.uninstall();
            QVERIFY(second.install());
            second.uninstall();
        }

#ifndef Q_OS_WIN
        // Real POSIX SIGINT and SIGTERM delivery via self-pipe + QSocketNotifier
        for (const int sig : {SIGINT, SIGTERM})
        {
            Cli::InterruptWatcher watcher;
            QVERIFY(watcher.install());
            QSignalSpy spy(&watcher, &Cli::InterruptWatcher::interrupted);

            SignalRaiser raiser(sig);
            QTimer::singleShot(10, &raiser, &SignalRaiser::raiseSignal);

            QVERIFY(spy.wait(2000));
            QCOMPARE(spy.count(), 1);

            // Auto-uninstalled on receipt: another watcher can install now
            Cli::InterruptWatcher next;
            QVERIFY(next.install());
            next.uninstall();
        }

        // Persistent mode (setOneShot(false)) delivers multiple signals until
        // explicitly uninstalled.
        {
            Cli::InterruptWatcher watcher;
            watcher.setOneShot(false);
            QVERIFY(watcher.install());
            QSignalSpy spy(&watcher, &Cli::InterruptWatcher::interrupted);

            SignalRaiser first_raiser(SIGTERM);
            QTimer::singleShot(10, &first_raiser, &SignalRaiser::raiseSignal);
            QVERIFY(spy.wait(2000));
            QCOMPARE(spy.count(), 1);

            SignalRaiser second_raiser(SIGINT);
            QTimer::singleShot(10, &second_raiser, &SignalRaiser::raiseSignal);
            QVERIFY(spy.wait(2000));
            QCOMPARE(spy.count(), 2);

            watcher.uninstall();
        }

        // Uninstall restores the previous signal handler cleanly
        {
            g_prev_sig_received = 0;
            struct sigaction prev_act{};
            struct sigaction orig_act{};
            prev_act.sa_handler = &testPrevSignalHandler;
            sigemptyset(&prev_act.sa_mask);
            QCOMPARE(::sigaction(SIGINT, &prev_act, &orig_act), 0);

            {
                Cli::InterruptWatcher watcher;
                QVERIFY(watcher.install());
                watcher.uninstall();
            }

            std::raise(SIGINT);
            const int received = g_prev_sig_received;
            ::sigaction(SIGINT, &orig_act, nullptr);
            QCOMPARE(received, SIGINT);
        }
#endif
    }

    void test_cleanEnvironmentStripsMacBackgroundVar()
    {
        constexpr char k_var[] =
            "QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM";
        const bool had_var = qEnvironmentVariableIsSet(k_var);
        const QByteArray prev_val = qgetenv(k_var);
        qputenv(k_var, "1");

        const QProcessEnvironment env = CleanEnviroment();

        if (had_var)
        {
            qputenv(k_var, prev_val);
        }
        else
        {
            qunsetenv(k_var);
        }

        QVERIFY(!env.contains(
            u"QT_MAC_DISABLE_FOREGROUND_APPLICATION_TRANSFORM"_s));
    }
};

QTEST_GUILESS_MAIN(CliTest)

#include "Cli_test.moc"
