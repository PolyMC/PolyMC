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
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>

#ifndef Q_OS_WIN
#include <csignal>
#include <unistd.h>
#endif

#include <cli/AccountCommands.h>
#include <cli/Command.h>
#include <cli/ExitCode.h>
#include <cli/Output.h>
#include <cli/Parser.h>
#include <cli/Registry.h>
#include <minecraft/auth/AccountList.h>
#include <minecraft/auth/AccountTask.h>
#include <minecraft/auth/MinecraftAccount.h>

using namespace Qt::StringLiterals;

namespace
{

constexpr QLatin1StringView k_secret_tokens[] = {
    "SECRET_MSA_ACCESS_TOKEN_111"_L1,
    "SECRET_MSA_REFRESH_TOKEN_222"_L1,
    "SECRET_USER_TOKEN_333"_L1,
    "SECRET_XBOX_TOKEN_444"_L1,
    "SECRET_MOJANG_XRP_TOKEN_555"_L1,
    "SECRET_YGG_ACCESS_TOKEN_666"_L1,
    "SECRET_CLIENT_TOKEN_777"_L1,
    "SECRET_MSA_CLIENT_ID_888"_L1,
};

constexpr QLatin1StringView k_forbidden_json_keys[] = {
    "token"_L1,         "accessToken"_L1,  "access_token"_L1,
    "refreshToken"_L1,  "refresh_token"_L1, "msaToken"_L1,
    "yggdrasilToken"_L1, "userToken"_L1,   "xboxApiToken"_L1,
    "clientToken"_L1,   "msa"_L1,          "ygg"_L1,
    "utoken"_L1,        "xrp-main"_L1,     "xrp-mc"_L1,
    "msaClientID"_L1,   "msa-client-id"_L1,
};

MinecraftAccountPtr makeSecretMsaAccount(const QString& profile_id,
                                         const QString& profile_name,
                                         const QString& gamertag,
                                         bool owns_minecraft)
{
    MinecraftAccountPtr account = MinecraftAccount::createBlankMSA();
    AccountData* data = account->accountData();
    data->msaClientID = QString(k_secret_tokens[7]);
    data->msaToken.token = QString(k_secret_tokens[0]);
    data->msaToken.refresh_token = QString(k_secret_tokens[1]);
    data->msaToken.validity = Validity::Assumed;
    data->userToken.token = QString(k_secret_tokens[2]);
    data->userToken.validity = Validity::Assumed;
    data->xboxApiToken.token = QString(k_secret_tokens[3]);
    data->xboxApiToken.validity = Validity::Assumed;
    if (!gamertag.isEmpty())
    {
        data->xboxApiToken.extra[u"gtg"_s] = gamertag;
    }
    data->mojangservicesToken.token = QString(k_secret_tokens[4]);
    data->mojangservicesToken.validity = Validity::Assumed;
    data->yggdrasilToken.token = QString(k_secret_tokens[5]);
    data->yggdrasilToken.validity = Validity::Assumed;
    if (!profile_id.isEmpty())
    {
        data->minecraftProfile.id = profile_id;
        data->minecraftProfile.name = profile_name;
        data->minecraftProfile.validity = Validity::Assumed;
    }
    data->minecraftEntitlement.ownsMinecraft = owns_minecraft;
    data->minecraftEntitlement.canPlayMinecraft = owns_minecraft;
    data->minecraftEntitlement.validity = Validity::Assumed;
    data->validity_ = Validity::Assumed;
    return account;
}

bool containsNoSecretTokensText(const QByteArray& raw)
{
    const QString text = QString::fromUtf8(raw);
    for (const QLatin1StringView secret : k_secret_tokens)
    {
        if (text.contains(secret))
        {
            return false;
        }
    }
    return true;
}

bool containsNoForbiddenJsonKeys(const QJsonValue& value)
{
    if (value.isObject())
    {
        const QJsonObject obj = value.toObject();
        for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
        {
            for (const QLatin1StringView forbidden : k_forbidden_json_keys)
            {
                if (it.key().compare(forbidden, Qt::CaseInsensitive) == 0)
                {
                    return false;
                }
            }
            if (!containsNoForbiddenJsonKeys(it.value()))
            {
                return false;
            }
        }
        return true;
    }
    if (value.isArray())
    {
        const QJsonArray arr = value.toArray();
        for (const QJsonValue& elem : arr)
        {
            if (!containsNoForbiddenJsonKeys(elem))
            {
                return false;
            }
        }
        return true;
    }
    if (value.isString())
    {
        const QString s = value.toString();
        for (const QLatin1StringView secret : k_secret_tokens)
        {
            if (s.contains(secret))
            {
                return false;
            }
        }
    }
    return true;
}

struct RunResult
{
    Cli::ExitCode m_code = Cli::ExitCode::GeneralFailure;
    QByteArray m_stdout;
    QByteArray m_stderr;
    bool m_finished = false;
};

RunResult runAccountCommand(AccountList& accounts, const QStringList& argv,
                            const QString& original_cwd = {})
{
    RunResult out;
    Cli::Registry registry;
    Cli::registerAccountCommands(registry, &accounts);

    const Cli::ParseResult parsed = Cli::Parser::parse(argv, registry);
    if (parsed.m_mode != Cli::ParseMode::Command || !parsed.m_command)
    {
        out.m_code = Cli::ExitCode::UsageError;
        out.m_stderr = parsed.m_message.toUtf8();
        return out;
    }

    QBuffer out_buf;
    QBuffer err_buf;
    out_buf.open(QIODevice::WriteOnly);
    err_buf.open(QIODevice::WriteOnly);

    Cli::Output output(parsed.m_json, parsed.m_quiet, &out_buf, &err_buf);
    Cli::Context ctx;
    ctx.m_app = nullptr;
    ctx.m_output = &output;
    ctx.m_original_cwd = original_cwd;
    ctx.m_args = parsed.m_command_args;

    QSignalSpy spy(parsed.m_command, &Cli::Command::finished);
    parsed.m_command->start(ctx);
    if (spy.count() == 1)
    {
        out.m_finished = true;
        out.m_code = spy.at(0).at(0).value<Cli::ExitCode>();
    }
    out.m_stdout = out_buf.data();
    out.m_stderr = err_buf.data();
    return out;
}

#ifndef Q_OS_WIN
class SigintTrigger : public QObject
{
    Q_OBJECT

public Q_SLOTS:
    void raiseSigint()
    {
        std::raise(SIGINT);
    }
};
#endif

}  // namespace

class AccountCliTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void testRegistryAndParsing()
    {
        Cli::Registry registry;
        Cli::registerBuiltinCommands(registry);

        QVERIFY(registry.hasGroup(u"account"_s));
        const QList<Cli::Command*> actions =
            registry.actionsInGroup(u"account"_s);
        QCOMPARE(actions.size(), 7);

        QVERIFY(registry.find(u"account"_s, u"list"_s) != nullptr);
        QVERIFY(!registry.find(u"account"_s, u"list"_s)->changesData());

        const QStringList mutating = {
            u"add-microsoft"_s, u"add-offline"_s, u"remove"_s,
            u"set-default"_s,   u"clear-default"_s, u"upload-skin"_s,
        };
        for (const QString& act : mutating)
        {
            Cli::Command* cmd = registry.find(u"account"_s, act);
            QVERIFY2(cmd != nullptr, qPrintable(act));
            QVERIFY2(cmd->changesData(), qPrintable(act));
        }

        // Group help
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"--help"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Help);
            QVERIFY(res.m_message.contains(u"add-microsoft"_s));
            QVERIFY(res.m_message.contains(u"upload-skin"_s));
        }

        // Missing required argument
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"add-offline"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"remove"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"set-default"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"upload-skin"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }

        // Valid upload-skin with short flags (including -a which is legacy in GUI mode)
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, u"skin.png"_s,
                 u"-a"_s, u"Steve"_s, u"-m"_s, u"slim"_s, u"--json"_s},
                registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::Command);
            QVERIFY(res.m_json);
            QCOMPARE(res.m_command_args.m_positional, QStringList{u"skin.png"_s});
            QCOMPARE(res.m_command_args.optionValue(u"account"_s), u"Steve"_s);
            QCOMPARE(res.m_command_args.optionValue(u"model"_s), u"slim"_s);
        }

        // Unknown option rejected
        {
            const auto res = Cli::Parser::parse(
                {u"polymc"_s, u"account"_s, u"list"_s, u"--bogus"_s}, registry);
            QCOMPARE(res.m_mode, Cli::ParseMode::UsageError);
        }
    }

    void testListAndNoTokenLeak()
    {
        AccountList accounts;
        const auto msa = makeSecretMsaAccount(
            u"069a79f444e94726a5befca90e38aaf5"_s, u"Steve"_s, u"SteveTag"_s,
            true);
        const auto offline = MinecraftAccount::createOffline(u"OfflineGuy"_s);
        const auto authlib = MinecraftAccount::createAuthlibInjectorFromUsername(
            u"authuser"_s, u"https://auth.example.com"_s);
        authlib->accountData()->setClientToken(QString(k_secret_tokens[6]));
        authlib->accountData()->yggdrasilToken.token =
            QString(k_secret_tokens[5]);
        accounts.addAccount(msa);
        accounts.addAccount(offline);
        accounts.addAccount(authlib);
        accounts.setDefaultAccount(msa);

        // JSON list
        const RunResult json_res = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"list"_s, u"--json"_s});
        QVERIFY(json_res.m_finished);
        QCOMPARE(json_res.m_code, Cli::ExitCode::Success);
        QVERIFY(containsNoSecretTokensText(json_res.m_stdout));
        QVERIFY(containsNoSecretTokensText(json_res.m_stderr));

        QJsonParseError err;
        const QJsonDocument doc =
            QJsonDocument::fromJson(json_res.m_stdout, &err);
        QCOMPARE(err.error, QJsonParseError::NoError);
        QVERIFY(doc.isArray());
        const QJsonArray arr = doc.array();
        QCOMPARE(arr.size(), 3);
        QVERIFY(containsNoForbiddenJsonKeys(arr));

        const QJsonObject first = arr.at(0).toObject();
        QCOMPARE(first.value(u"index"_s).toInt(-1), 0);
        QCOMPARE(first.value(u"profileId"_s).toString(),
                 u"069a79f444e94726a5befca90e38aaf5"_s);
        QCOMPARE(first.value(u"profileName"_s).toString(), u"Steve"_s);
        QCOMPARE(first.value(u"displayName"_s).toString(), u"SteveTag"_s);
        QCOMPARE(first.value(u"type"_s).toString(), u"msa"_s);
        QCOMPARE(first.value(u"default"_s).toBool(), true);
        QCOMPARE(first.value(u"ownsMinecraft"_s).toBool(), true);

        const QJsonObject third = arr.at(2).toObject();
        QCOMPARE(third.value(u"index"_s).toInt(-1), 2);
        QCOMPARE(third.value(u"authlibServer"_s).toString(),
                 u"https://auth.example.com"_s);

        // Filtered JSON list keeps original list index
        const RunResult authlib_only = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"list"_s, u"--type"_s,
                       u"authlib-injector"_s, u"--json"_s});
        QCOMPARE(authlib_only.m_code, Cli::ExitCode::Success);
        const QJsonArray authlib_arr =
            QJsonDocument::fromJson(authlib_only.m_stdout).array();
        QCOMPARE(authlib_arr.size(), 1);
        QCOMPARE(authlib_arr.at(0).toObject().value(u"index"_s).toInt(-1), 2);

        // Plain list
        const RunResult plain_res =
            runAccountCommand(accounts, {u"polymc"_s, u"account"_s, u"list"_s});
        QCOMPARE(plain_res.m_code, Cli::ExitCode::Success);
        QVERIFY(containsNoSecretTokensText(plain_res.m_stdout));
        const QStringList lines =
            QString::fromUtf8(plain_res.m_stdout).split(u'\n', Qt::SkipEmptyParts);
        QCOMPARE(lines.size(), 3);
        QVERIFY(lines.at(0).startsWith(u"0\t*\tSteve\tmsa\t"_s));
        QVERIFY(lines.at(1).startsWith(u"1\t-\tOfflineGuy\toffline\t"_s));

        // Invalid --type
        const RunResult bad_type = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"list"_s, u"--type"_s,
                       u"invalid"_s, u"--json"_s});
        QCOMPARE(bad_type.m_code, Cli::ExitCode::UsageError);
    }

    void testAddOffline()
    {
        AccountList accounts;
        if (!accounts.drmCheck())
        {
            // Strict DRM build: offline blocked before owning MSA account exists
            const RunResult blocked = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"add-offline"_s,
                           u"PlayerOne"_s, u"--json"_s});
            QCOMPARE(blocked.m_code, Cli::ExitCode::AuthFailure);
            QCOMPARE(accounts.count(), 0);

            accounts.addAccount(makeSecretMsaAccount(
                u"11111111111111111111111111111111"_s, u"Owner"_s,
                u"OwnerTag"_s, true));
        }

        const int initial_count = accounts.count();

        // Invalid username -> UsageError
        const RunResult bad = runAccountCommand(
            accounts,
            {u"polymc"_s, u"account"_s, u"add-offline"_s, u"a"_s, u"--json"_s});
        QCOMPARE(bad.m_code, Cli::ExitCode::UsageError);
        QCOMPARE(accounts.count(), initial_count);

        // Valid username -> Success
        const RunResult ok = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"add-offline"_s,
                       u"PlayerOne"_s, u"--json"_s});
        QCOMPARE(ok.m_code, Cli::ExitCode::Success);
        QCOMPARE(accounts.count(), initial_count + 1);
        const QJsonObject obj = QJsonDocument::fromJson(ok.m_stdout).object();
        QVERIFY(containsNoForbiddenJsonKeys(obj));
        QCOMPARE(obj.value(u"profileName"_s).toString(), u"PlayerOne"_s);
        QCOMPARE(obj.value(u"type"_s).toString(), u"offline"_s);
        if (initial_count == 0)
        {
            QCOMPARE(obj.value(u"default"_s).toBool(), true);
        }

        // Relaxed username rules
        const RunResult relaxed = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"add-offline"_s,
                       u"Custom Name!"_s, u"--ignore-username-rules"_s});
        QCOMPARE(relaxed.m_code, Cli::ExitCode::Success);
        QCOMPARE(accounts.count(), initial_count + 2);

        // Control chars rejected even with --ignore-username-rules
        const RunResult ctrl = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"add-offline"_s,
                       u"bad\nname"_s, u"--ignore-username-rules"_s});
        QCOMPARE(ctrl.m_code, Cli::ExitCode::UsageError);
        QCOMPARE(accounts.count(), initial_count + 2);
    }

    void testRemove()
    {
        AccountList accounts;
        const auto msa_steve = makeSecretMsaAccount(
            u"069a79f444e94726a5befca90e38aaf5"_s, u"Steve"_s, u"SteveTag"_s,
            true);
        const auto offline_steve = MinecraftAccount::createOffline(u"Steve"_s);
        accounts.addAccount(msa_steve);
        accounts.addAccount(offline_steve);
        accounts.setDefaultAccount(msa_steve);

        // Not found
        const RunResult missing = runAccountCommand(
            accounts,
            {u"polymc"_s, u"account"_s, u"remove"_s, u"Ghost"_s, u"--yes"_s});
        QCOMPARE(missing.m_code, Cli::ExitCode::NotFound);

        // Ambiguous name -> UsageError
        const RunResult ambig = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"remove"_s, u"Steve"_s,
                       u"--yes"_s, u"--json"_s});
        QCOMPARE(ambig.m_code, Cli::ExitCode::UsageError);
        QCOMPARE(accounts.count(), 2);

        // Disambiguated without --yes -> UserActionNeeded (8)
        const RunResult no_yes = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"remove"_s, u"Steve"_s,
                       u"--type"_s, u"msa"_s, u"--json"_s});
        QCOMPARE(no_yes.m_code, Cli::ExitCode::UserActionNeeded);
        QCOMPARE(accounts.count(), 2);
        QVERIFY(containsNoSecretTokensText(no_yes.m_stdout));
        const QJsonObject no_yes_err =
            QJsonDocument::fromJson(no_yes.m_stdout).object().value(u"error"_s).toObject();
        QVERIFY(containsNoForbiddenJsonKeys(no_yes_err));
        QCOMPARE(no_yes_err.value(u"exitCode"_s).toInt(), 8);
        QCOMPARE(no_yes_err.value(u"details"_s)
                     .toObject()
                     .value(u"requiredFlag"_s)
                     .toString(),
                 u"--yes"_s);

        // Remove default MSA account with --yes by hyphenated UUID
        const RunResult removed = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"remove"_s,
                       u"069a79f4-44e9-4726-a5be-fca90e38aaf5"_s, u"--yes"_s,
                       u"--json"_s});
        QCOMPARE(removed.m_code, Cli::ExitCode::Success);
        QCOMPARE(accounts.count(), 1);
        QVERIFY(accounts.defaultAccount() == nullptr);
        QVERIFY(containsNoSecretTokensText(removed.m_stdout));
        const QJsonObject rem_obj =
            QJsonDocument::fromJson(removed.m_stdout).object();
        QVERIFY(containsNoForbiddenJsonKeys(rem_obj));
        QCOMPARE(rem_obj.value(u"removed"_s).toBool(), true);
        QCOMPARE(rem_obj.value(u"wasDefault"_s).toBool(), true);

        // Player name "Bob" vs gamertag "Bob" on another account must not delete
        AccountList mixed;
        mixed.addAccount(MinecraftAccount::createOffline(u"Bob"_s));
        mixed.addAccount(makeSecretMsaAccount(
            u"33333333333333333333333333333333"_s, u"Robert"_s, u"Bob"_s, true));
        const RunResult mixed_ambig = runAccountCommand(
            mixed, {u"polymc"_s, u"account"_s, u"remove"_s, u"Bob"_s,
                    u"--yes"_s, u"--json"_s});
        QCOMPARE(mixed_ambig.m_code, Cli::ExitCode::UsageError);
        QCOMPARE(mixed.count(), 2);

        // Duplicate authlib-injector profile ID on two servers + duplicate
        // profileless MSA gamertags must be selectable via --index N
        AccountList dupes;
        const auto auth_a = MinecraftAccount::createAuthlibInjectorFromUsername(
            u"usera"_s, u"https://auth-a.example"_s);
        auth_a->accountData()->minecraftProfile.id =
            u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s;
        auth_a->accountData()->minecraftProfile.name = u"SharedName"_s;
        const auto auth_b = MinecraftAccount::createAuthlibInjectorFromUsername(
            u"userb"_s, u"https://auth-b.example"_s);
        auth_b->accountData()->minecraftProfile.id =
            u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s;
        auth_b->accountData()->minecraftProfile.name = u"SharedName"_s;
        const auto msa_no_prof_1 =
            makeSecretMsaAccount(QString(), QString(), u"SameTag"_s, false);
        const auto msa_no_prof_2 =
            makeSecretMsaAccount(QString(), QString(), u"SameTag"_s, false);
        dupes.addAccount(auth_a);
        dupes.addAccount(auth_b);
        dupes.addAccount(msa_no_prof_1);
        dupes.addAccount(msa_no_prof_2);

        // Ambiguous authlib ID reports both server addresses and indices
        const RunResult auth_ambig = runAccountCommand(
            dupes, {u"polymc"_s, u"account"_s, u"set-default"_s,
                    u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s, u"--json"_s});
        QCOMPARE(auth_ambig.m_code, Cli::ExitCode::UsageError);
        const QString auth_err = QString::fromUtf8(auth_ambig.m_stderr);
        QVERIFY(auth_err.contains(u"https://auth-a.example"_s));
        QVERIFY(auth_err.contains(u"https://auth-b.example"_s));

        // --index 1 selects auth_b
        const RunResult auth_pick = runAccountCommand(
            dupes, {u"polymc"_s, u"account"_s, u"set-default"_s,
                    u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s, u"--index"_s,
                    u"1"_s, u"--json"_s});
        QCOMPARE(auth_pick.m_code, Cli::ExitCode::Success);
        QCOMPARE(dupes.defaultAccount(), auth_b);
        QCOMPARE(QJsonDocument::fromJson(auth_pick.m_stdout)
                     .object()
                     .value(u"defaultAccount"_s)
                     .toObject()
                     .value(u"authlibServer"_s)
                     .toString(),
                 u"https://auth-b.example"_s);

        // Out-of-match --index returns NotFound; negative returns UsageError
        QCOMPARE(runAccountCommand(dupes,
                                   {u"polymc"_s, u"account"_s, u"remove"_s,
                                    u"SameTag"_s, u"--index"_s, u"0"_s,
                                    u"--yes"_s})
                     .m_code,
                 Cli::ExitCode::NotFound);
        QCOMPARE(runAccountCommand(dupes,
                                   {u"polymc"_s, u"account"_s, u"remove"_s,
                                    u"SameTag"_s, u"--index"_s, u"-1"_s,
                                    u"--yes"_s})
                     .m_code,
                 Cli::ExitCode::UsageError);

        // --index 3 removes the second profileless MSA account cleanly
        const RunResult msa_rem = runAccountCommand(
            dupes, {u"polymc"_s, u"account"_s, u"remove"_s, u"SameTag"_s,
                    u"--index"_s, u"3"_s, u"--yes"_s, u"--json"_s});
        QCOMPARE(msa_rem.m_code, Cli::ExitCode::Success);
        QCOMPARE(dupes.count(), 3);
        QCOMPARE(dupes.at(2), msa_no_prof_1);
    }

    void testSetAndClearDefault()
    {
        AccountList accounts;
        const auto msa = makeSecretMsaAccount(
            u"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"_s, u"Alex"_s, u"AlexTag"_s,
            true);
        const auto offline = MinecraftAccount::createOffline(u"Alex"_s);
        accounts.addAccount(msa);
        accounts.addAccount(offline);

        // Ambiguous -> UsageError
        const RunResult ambig = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"set-default"_s, u"Alex"_s});
        QCOMPARE(ambig.m_code, Cli::ExitCode::UsageError);

        // Disambiguated by gamertag
        const RunResult set_res = runAccountCommand(
            accounts, {u"polymc"_s, u"account"_s, u"set-default"_s,
                       u"AlexTag"_s, u"--json"_s});
        QCOMPARE(set_res.m_code, Cli::ExitCode::Success);
        QCOMPARE(accounts.defaultAccount(), msa);
        const QJsonObject set_obj =
            QJsonDocument::fromJson(set_res.m_stdout).object();
        QVERIFY(containsNoForbiddenJsonKeys(set_obj));
        QCOMPARE(set_obj.value(u"defaultAccount"_s)
                     .toObject()
                     .value(u"profileName"_s)
                     .toString(),
                 u"Alex"_s);

        // Clear default
        const RunResult clear_res = runAccountCommand(
            accounts,
            {u"polymc"_s, u"account"_s, u"clear-default"_s, u"--json"_s});
        QCOMPARE(clear_res.m_code, Cli::ExitCode::Success);
        QVERIFY(accounts.defaultAccount() == nullptr);
        const QJsonObject clear_obj =
            QJsonDocument::fromJson(clear_res.m_stdout).object();
        QVERIFY(clear_obj.value(u"defaultAccount"_s).isNull());
    }

    void testUploadSkinLocalValidation()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        const QString png_path = temp_dir.filePath(u"valid_skin.png"_s);
        QImage skin(64, 64, QImage::Format_ARGB32);
        skin.fill(Qt::green);
        QVERIFY(skin.save(png_path, "PNG"));

        const QString txt_path = temp_dir.filePath(u"not_png.txt"_s);
        {
            QFile f(txt_path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("not a png");
        }

        AccountList accounts;
        const auto msa = makeSecretMsaAccount(
            u"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"_s, u"SkinMsa"_s,
            u"SkinTag"_s, true);
        const auto offline = MinecraftAccount::createOffline(u"SkinOff"_s);
        const auto authlib = MinecraftAccount::createAuthlibInjectorFromUsername(
            u"skinauth"_s, u"https://auth.example.com"_s);
        accounts.addAccount(msa);
        accounts.addAccount(offline);
        accounts.addAccount(authlib);

        // No default account set and no --account -> NotFound
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, png_path});
            QCOMPARE(res.m_code, Cli::ExitCode::NotFound);
        }

        // --type without --account -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           png_path, u"--type"_s, u"msa"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Invalid --model -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           png_path, u"-a"_s, u"SkinMsa"_s, u"-m"_s,
                           u"wide"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Offline account rejected -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           png_path, u"-a"_s, u"SkinOff"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // AuthlibInjector account rejected -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           png_path, u"-a"_s, u"skinauth"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        accounts.setDefaultAccount(msa);

        // Missing file -> NotFound
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           temp_dir.filePath(u"missing.png"_s)});
            QCOMPARE(res.m_code, Cli::ExitCode::NotFound);
        }

        // Non-PNG file -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, txt_path});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Directory -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, temp_dir.path()});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Remote URL -> UsageError
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           u"https://example.com/skin.png"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Empty skin path -> UsageError (not NotFound)
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, u"   "_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

#ifndef Q_OS_WIN
        // Unreadable skin file -> GeneralFailure (1), not UsageError (2)
        if (::geteuid() != 0)
        {
            const QString unreadable_path =
                temp_dir.filePath(u"unreadable.png"_s);
            QVERIFY(skin.save(unreadable_path, "PNG"));
            QFile uf(unreadable_path);
            QVERIFY(uf.setPermissions(QFileDevice::Permissions()));
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                           unreadable_path});
            uf.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
            QCOMPARE(res.m_code, Cli::ExitCode::GeneralFailure);
        }
#endif

        // Relative path resolved against m_original_cwd reaches auth check
        // (MSA needs refresh, no Application/SupportsMSA -> AuthFailure)
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s,
                 u"valid_skin.png"_s, u"--model"_s, u"slim"_s, u"--json"_s},
                temp_dir.path());
            QCOMPARE(res.m_code, Cli::ExitCode::AuthFailure);
            QVERIFY(containsNoSecretTokensText(res.m_stdout));
            QVERIFY(containsNoSecretTokensText(res.m_stderr));
        }

        // Expired MSA account with neither access nor refresh token -> AuthFailure
        msa->accountData()->msaToken.refresh_token.clear();
        msa->accountData()->yggdrasilToken.token.clear();
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"upload-skin"_s, png_path});
            QCOMPARE(res.m_code, Cli::ExitCode::AuthFailure);
        }
    }

    void testAddMicrosoftValidationAndFlow()
    {
        AccountList accounts;

        // --quiet rejected so device-code prompt is never silently suppressed
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"add-microsoft"_s,
                           u"--quiet"_s, u"--json"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Invalid timeout values -> UsageError
        const QStringList bad_timeouts = {u"0"_s, u"-5"_s, u"abc"_s,
                                          u"86401"_s};
        for (const QString& bad_t : bad_timeouts)
        {
            const RunResult res = runAccountCommand(
                accounts, {u"polymc"_s, u"account"_s, u"add-microsoft"_s,
                           u"--timeout"_s, bad_t, u"--json"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::UsageError);
        }

        // Missing SupportsMSA capability (m_app == nullptr) -> AuthFailure
        {
            const RunResult res = runAccountCommand(
                accounts,
                {u"polymc"_s, u"account"_s, u"add-microsoft"_s, u"--json"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::AuthFailure);
        }

        // Device-code JSON event shape
        {
            const QJsonObject ev = Cli::deviceCodeEventToJson(
                QUrl(u"https://www.microsoft.com/link"_s), u"WXYZ1234"_s, 900);
            QVERIFY(containsNoForbiddenJsonKeys(ev));
            QCOMPARE(ev.value(u"event"_s).toString(), u"device-code"_s);
            QCOMPARE(ev.value(u"verificationUri"_s).toString(),
                     u"https://www.microsoft.com/link"_s);
            QCOMPARE(ev.value(u"verificationUriComplete"_s).toString(),
                     u"https://www.microsoft.com/link?otc=WXYZ1234"_s);
            QCOMPARE(ev.value(u"userCode"_s).toString(), u"WXYZ1234"_s);
            QCOMPARE(ev.value(u"expiresIn"_s).toInt(), 900);
        }

        // Device-code stderr prompt + timeout handling in JSON mode
        {
            const auto fake_msa = makeSecretMsaAccount(
                u"cccccccccccccccccccccccccccccccc"_s, u"TimeoutUser"_s,
                u"TimeoutTag"_s, true);
            AccountTask pending_task(
                std::make_shared<AccountData>(*fake_msa->accountData()),
                AccountTask::Flow::MSALogin);
            QBuffer out_buf;
            QBuffer err_buf;
            out_buf.open(QIODevice::WriteOnly);
            err_buf.open(QIODevice::WriteOnly);
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::AccountAddMicrosoftCommand cmd(&accounts);
            QSignalSpy spy(&cmd, &Cli::Command::finished);
            cmd.attachLoginTask(&output, &accounts, fake_msa, &pending_task, 25);

            Q_EMIT pending_task.showVerificationUriAndCode(
                QUrl(u"https://www.microsoft.com/link"_s), u"CODE9999"_s, 900);

            // Stderr has JSON device-code event; stdout still empty before finish
            QVERIFY(out_buf.data().isEmpty());
            const QJsonDocument prompt_doc =
                QJsonDocument::fromJson(err_buf.data().trimmed());
            QVERIFY(prompt_doc.isObject());
            QCOMPARE(prompt_doc.object().value(u"event"_s).toString(),
                     u"device-code"_s);
            QCOMPARE(prompt_doc.object().value(u"userCode"_s).toString(),
                     u"CODE9999"_s);

            QVERIFY(spy.wait(2000));
            QCOMPARE(spy.count(), 1);
            QCOMPARE(spy.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::AuthFailure);
            const QJsonObject err_root =
                QJsonDocument::fromJson(out_buf.data()).object();
            QCOMPARE(err_root.value(u"error"_s)
                         .toObject()
                         .value(u"details"_s)
                         .toObject()
                         .value(u"reason"_s)
                         .toString(),
                     u"timeout"_s);
            QCOMPARE(accounts.count(), 0);
        }

#ifndef Q_OS_WIN
        // Real POSIX SIGINT Ctrl+C handling via self-pipe + QSocketNotifier
        {
            const auto fake_msa = makeSecretMsaAccount(
                u"dddddddddddddddddddddddddddddddd"_s, u"CancelUser"_s,
                u"CancelTag"_s, true);
            AccountTask pending_task(
                std::make_shared<AccountData>(*fake_msa->accountData()),
                AccountTask::Flow::MSALogin);
            QBuffer out_buf;
            QBuffer err_buf;
            out_buf.open(QIODevice::WriteOnly);
            err_buf.open(QIODevice::WriteOnly);
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::AccountAddMicrosoftCommand cmd(&accounts);
            QSignalSpy spy(&cmd, &Cli::Command::finished);
            cmd.attachLoginTask(&output, &accounts, fake_msa, &pending_task,
                                10000);

            SigintTrigger trigger;
            QTimer::singleShot(10, &trigger, &SigintTrigger::raiseSigint);

            QVERIFY(spy.wait(2000));
            QCOMPARE(spy.count(), 1);
            QCOMPARE(spy.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::AuthFailure);
            const QJsonObject err_root =
                QJsonDocument::fromJson(out_buf.data()).object();
            QCOMPARE(err_root.value(u"error"_s)
                         .toObject()
                         .value(u"details"_s)
                         .toObject()
                         .value(u"reason"_s)
                         .toString(),
                     u"cancelled"_s);
            QCOMPARE(accounts.count(), 0);
        }
#endif

        // Completion success adds account, sets default if first, leaks no tokens
        {
            const auto fake_msa = makeSecretMsaAccount(
                u"eeeeeeeeeeeeeeeeeeeeeeeeeeeeeeee"_s, u"SignedIn"_s,
                u"SignedInTag"_s, true);
            AccountTask local_complete_task(
                std::make_shared<AccountData>(*fake_msa->accountData()),
                AccountTask::Flow::Offline);
            QBuffer out_buf;
            QBuffer err_buf;
            out_buf.open(QIODevice::WriteOnly);
            err_buf.open(QIODevice::WriteOnly);
            Cli::Output output(true, false, &out_buf, &err_buf);

            Cli::AccountAddMicrosoftCommand cmd(&accounts);
            QSignalSpy spy(&cmd, &Cli::Command::finished);
            cmd.attachLoginTask(&output, &accounts, fake_msa,
                                &local_complete_task, 0);
            local_complete_task.start();

            QCOMPARE(spy.count(), 1);
            QCOMPARE(spy.at(0).at(0).value<Cli::ExitCode>(),
                     Cli::ExitCode::Success);
            QCOMPARE(accounts.count(), 1);
            QCOMPARE(accounts.defaultAccount(), fake_msa);
            QVERIFY(containsNoSecretTokensText(out_buf.data()));
            QVERIFY(containsNoSecretTokensText(err_buf.data()));
            const QJsonObject obj =
                QJsonDocument::fromJson(out_buf.data()).object();
            QVERIFY(containsNoForbiddenJsonKeys(obj));
            QCOMPARE(obj.value(u"profileName"_s).toString(), u"SignedIn"_s);
            QCOMPARE(obj.value(u"default"_s).toBool(), true);
        }
    }

    void testPersistenceAndPermissions()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());
        const QString accounts_path = temp_dir.filePath(u"accounts.json"_s);

        // Start with loose 0644 permissions on existing accounts.json;
        // modifying through CLI must tighten permissions to 0600.
        {
            QFile seed(accounts_path);
            QVERIFY(seed.open(QIODevice::WriteOnly));
            seed.write("{\"formatVersion\":3,\"accounts\":[]}");
            seed.close();
#ifndef Q_OS_WIN
            QVERIFY(seed.setPermissions(QFile::ReadOwner | QFile::WriteOwner |
                                        QFile::ReadGroup | QFile::ReadOther));
#endif
        }

        AccountList accounts;
        accounts.setListFilePath(accounts_path, true);
        const auto msa = makeSecretMsaAccount(
            u"ffffffffffffffffffffffffffffffff"_s, u"PersistMsa"_s,
            u"PersistTag"_s, true);
        accounts.addAccount(msa);
        accounts.setDefaultAccount(msa);

        QCOMPARE(runAccountCommand(accounts,
                                   {u"polymc"_s, u"account"_s, u"add-offline"_s,
                                    u"PersistOff"_s})
                     .m_code,
                 Cli::ExitCode::Success);
        QCOMPARE(runAccountCommand(accounts,
                                   {u"polymc"_s, u"account"_s, u"set-default"_s,
                                    u"PersistOff"_s})
                     .m_code,
                 Cli::ExitCode::Success);

#ifndef Q_OS_WIN
        const QFileDevice::Permissions perms =
            QFileInfo(accounts_path).permissions();
        const QFileDevice::Permissions disallowed =
            QFile::ReadGroup | QFile::WriteGroup | QFile::ExeGroup |
            QFile::ReadOther | QFile::WriteOther | QFile::ExeOther;
        QCOMPARE(perms & disallowed, QFileDevice::Permissions());
        QVERIFY((perms & QFile::ReadOwner) != 0);
        QVERIFY((perms & QFile::WriteOwner) != 0);
#endif

        AccountList reloaded;
        reloaded.setListFilePath(accounts_path, false);
        QVERIFY(reloaded.loadList());
        QCOMPARE(reloaded.count(), 2);
        QVERIFY(reloaded.defaultAccount() != nullptr);
        QCOMPARE(reloaded.defaultAccount()->profileName(), u"PersistOff"_s);
    }

    void testDamagedAccountsFileNotOverwritten()
    {
        QTemporaryDir temp_dir;
        QVERIFY(temp_dir.isValid());

        // Missing file stays fine (no load error, empty list succeeds).
        {
            AccountList missing;
            missing.setListFilePath(temp_dir.filePath(u"missing.json"_s), true);
            missing.loadList();
            const RunResult res = runAccountCommand(
                missing, {u"polymc"_s, u"account"_s, u"list"_s, u"--json"_s});
            QCOMPARE(res.m_code, Cli::ExitCode::Success);
            QCOMPARE(res.m_stdout.trimmed(), QByteArray("[]"));
        }

        // Case 1: Extra comma breaks JSON syntax.
        const QString trailing_comma_path =
            temp_dir.filePath(u"accounts_comma.json"_s);
        const QByteArray trailing_comma_bytes =
            "{\"formatVersion\":3,\"accounts\":[{\"type\":\"MSA\",}],}\n";
        {
            QFile f(trailing_comma_path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(trailing_comma_bytes), trailing_comma_bytes.size());
        }

        // Case 2: Valid JSON with a real MSA entry plus an unreadable entry.
        const QString bad_entry_path =
            temp_dir.filePath(u"accounts_entry.json"_s);
        const QByteArray bad_entry_bytes =
            "{\"formatVersion\":3,\"accounts\":["
            "{\"active\":true,\"type\":\"MSA\","
            "\"profile\":{\"id\":\"069a79f444e94726a5befca90e38aaf5\","
            "\"name\":\"Steve\"}},"
            "{\"type\":\"BogusType\"}"
            "]}\n";
        {
            QFile f(bad_entry_path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bad_entry_bytes), bad_entry_bytes.size());
        }

        // Case 3: Unsupported / missing formatVersion must not be renamed away.
        const QString bad_version_path =
            temp_dir.filePath(u"accounts_badver.json"_s);
        const QByteArray bad_version_bytes =
            "{\"formatVersion\":999,\"accounts\":[]}\n";
        {
            QFile f(bad_version_path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QCOMPARE(f.write(bad_version_bytes), bad_version_bytes.size());
        }

        const QString png_path = temp_dir.filePath(u"skin.png"_s);
        QImage skin(64, 64, QImage::Format_ARGB32);
        skin.fill(Qt::blue);
        QVERIFY(skin.save(png_path, "PNG"));

        const QList<std::pair<QString, QByteArray>> cases = {
            {trailing_comma_path, trailing_comma_bytes},
            {bad_entry_path, bad_entry_bytes},
            {bad_version_path, bad_version_bytes},
        };
        const QList<QStringList> commands = {
            {u"polymc"_s, u"account"_s, u"list"_s, u"--json"_s},
            {u"polymc"_s, u"account"_s, u"add-offline"_s, u"Bob"_s, u"--json"_s},
            {u"polymc"_s, u"account"_s, u"add-microsoft"_s, u"--json"_s},
            {u"polymc"_s, u"account"_s, u"remove"_s, u"Steve"_s, u"--yes"_s,
             u"--json"_s},
            {u"polymc"_s, u"account"_s, u"set-default"_s, u"Steve"_s,
             u"--json"_s},
            {u"polymc"_s, u"account"_s, u"clear-default"_s, u"--json"_s},
            {u"polymc"_s, u"account"_s, u"upload-skin"_s, png_path, u"-a"_s,
             u"Steve"_s, u"--json"_s},
        };

        for (const auto& [path, original] : cases)
        {
            AccountList damaged;
            damaged.setListFilePath(path, true);
            damaged.loadList();

            for (const QStringList& argv : commands)
            {
                const RunResult res = runAccountCommand(damaged, argv);
                QCOMPARE(res.m_code, Cli::ExitCode::GeneralFailure);
                QFile check(path);
                QVERIFY(check.open(QIODevice::ReadOnly));
                QCOMPARE(check.readAll(), original);
            }
            QVERIFY(!damaged.saveList());
            QFile check(path);
            QVERIFY(check.open(QIODevice::ReadOnly));
            QCOMPARE(check.readAll(), original);
        }
    }

    void testPlainErrorText()
    {
        // Xbox STS missing profile message keeps URL and drops <a> tag
        const QString xbox_no_profile =
            u"This Microsoft account does not have an XBox Live profile. Buy "
            "the game on <a href=\"https://www.minecraft.net/en-us/store/"
            "minecraft-java-edition\">minecraft.net</a> first."_s;
        const QString plain_xbox = Cli::plainErrorText(xbox_no_profile);
        QVERIFY(!plain_xbox.contains(u"<a"_s));
        QVERIFY(!plain_xbox.contains(u"</a>"_s));
        QVERIFY(plain_xbox.contains(
            u"https://www.minecraft.net/en-us/store/minecraft-java-edition"_s));
        QVERIFY(plain_xbox.contains(u"minecraft.net"_s));

        // Xbox STS underage message
        const QString xbox_underage =
            u"Please set up your account according to "
            "<a href=\"https://help.minecraft.net/hc/en-us/articles/"
            "4403181904525\">help.minecraft.net</a>."_s;
        const QString plain_underage = Cli::plainErrorText(xbox_underage);
        QVERIFY(!plain_underage.contains(u"<a"_s));
        QVERIFY(plain_underage.contains(
            u"https://help.minecraft.net/hc/en-us/articles/4403181904525"_s));

        // SSL HTML list message becomes clean plain text
        const QString ssl_html =
            u"<b>SSL Handshake failed.</b><br/>Causes:<br/>"
            "<ul><li>Check certs &amp; clock.</li></ul>"_s;
        const QString plain_ssl = Cli::plainErrorText(ssl_html);
        QVERIFY(!plain_ssl.contains(u"<b>"_s));
        QVERIFY(!plain_ssl.contains(u"<br"_s));
        QVERIFY(!plain_ssl.contains(u"<li>"_s));
        QVERIFY(plain_ssl.contains(u"SSL Handshake failed."_s));
        QVERIFY(plain_ssl.contains(u"Check certs & clock."_s));

        // Non-HTML angle brackets stay intact
        QCOMPARE(Cli::plainErrorText(u"Account <Offline> failed."_s),
                 u"Account <Offline> failed."_s);
    }
};

QTEST_GUILESS_MAIN(AccountCliTest)

#include "AccountCli_test.moc"
