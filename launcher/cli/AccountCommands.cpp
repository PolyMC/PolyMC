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

#include "cli/AccountCommands.h"

#include "Application.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "minecraft/auth/AccountList.h"
#include "minecraft/auth/AccountTask.h"
#include "minecraft/auth/MSAOAuth.h"
#include "minecraft/services/ProfileServices.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSocketNotifier>
#include <QUrl>

#include <cerrno>
#include <csignal>
#include <memory>
#include <optional>
#include <utility>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

using namespace Qt::StringLiterals;

namespace Cli
{

namespace AccountDetail
{

constexpr qint64 k_max_timeout_seconds = 86400;

#ifndef Q_OS_WIN
QMutex g_interrupt_mutex;
bool g_interrupt_in_use = false;
volatile sig_atomic_t g_interrupt_write_fd = -1;

void posixInterruptSignalHandler(int sig) noexcept
{
    const int saved_errno = errno;
    const int fd = static_cast<int>(g_interrupt_write_fd);
    if (fd >= 0)
    {
        const unsigned char byte = static_cast<unsigned char>(sig);
        if (::write(fd, &byte, 1) < 0)
        {
        }
    }
    errno = saved_errno;
}

bool setFdFlags(int fd) noexcept
{
    const int fd_flags = ::fcntl(fd, F_GETFD);
    if (fd_flags == -1 || ::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC) == -1)
    {
        return false;
    }
    const int status_flags = ::fcntl(fd, F_GETFL);
    if (status_flags == -1 ||
        ::fcntl(fd, F_SETFL, status_flags | O_NONBLOCK) == -1)
    {
        return false;
    }
    return true;
}
#else
QMutex g_win_interrupt_mutex;
InterruptWatcher* g_win_interrupt_target = nullptr;

BOOL WINAPI winConsoleCtrlHandler(DWORD ctrl_type)
{
    if (ctrl_type != CTRL_C_EVENT && ctrl_type != CTRL_BREAK_EVENT &&
        ctrl_type != CTRL_CLOSE_EVENT)
    {
        return FALSE;
    }
    QMutexLocker locker(&g_win_interrupt_mutex);
    if (g_win_interrupt_target)
    {
        QMetaObject::invokeMethod(g_win_interrupt_target, "onWinCtrlEvent",
                                  Qt::QueuedConnection);
        return TRUE;
    }
    return FALSE;
}
#endif

QLatin1StringView accountStateName(AccountState state) noexcept
{
    switch (state)
    {
        case AccountState::Unchecked:
            return "unchecked"_L1;
        case AccountState::Offline:
            return "offline"_L1;
        case AccountState::Working:
            return "working"_L1;
        case AccountState::Online:
            return "online"_L1;
        case AccountState::Disabled:
            return "disabled"_L1;
        case AccountState::Errored:
            return "errored"_L1;
        case AccountState::Expired:
            return "expired"_L1;
        case AccountState::Queued:
            return "queued"_L1;
        case AccountState::Gone:
            return "gone"_L1;
    }
    return "unknown"_L1;
}

QString accountLabel(const MinecraftAccountPtr& account)
{
    const QString& profile_name =
        account->accountData()->minecraftProfile.name;
    return profile_name.isEmpty() ? account->accountDisplayString()
                                  : profile_name;
}

AccountList* resolveAccountList(const Context& context,
                                AccountList* override_list)
{
    AccountList* accounts =
        override_list ? override_list
                      : (context.m_app ? context.m_app->accounts() : nullptr);
    if (!accounts)
    {
        context.m_output->writeError(ExitCode::GeneralFailure,
                                     u"Account list is not available."_s);
        return nullptr;
    }
    if (accounts->hasLoadError())
    {
        context.m_output->writeError(ExitCode::GeneralFailure,
                                     accounts->loadError());
        return nullptr;
    }
    return accounts;
}

int findAccountIndex(const AccountList& accounts,
                     const MinecraftAccountPtr& target)
{
    for (int i = 0; i < accounts.count(); ++i)
    {
        if (accounts.at(i) == target)
        {
            return i;
        }
    }
    return -1;
}

bool parseOptionalTypeFilter(const ParsedCommandArgs& args, Output& output,
                             std::optional<AccountType>& out)
{
    out.reset();
    if (!args.hasOption(u"type"_s))
    {
        return true;
    }
    const auto parsed = AccountList::parseAccountType(args.optionValue(u"type"_s));
    if (!parsed)
    {
        output.writeError(ExitCode::UsageError, parsed.error());
        return false;
    }
    out = parsed.value();
    return true;
}

bool parseOptionalIndexFilter(const ParsedCommandArgs& args, Output& output,
                              std::optional<int>& out)
{
    out.reset();
    if (!args.hasOption(u"index"_s))
    {
        return true;
    }
    const QString raw = args.optionValue(u"index"_s).trimmed();
    bool ok = false;
    const int idx = raw.toInt(&ok);
    if (!ok || idx < 0)
    {
        output.writeError(
            ExitCode::UsageError,
            u"Invalid index '%1'. Expected a non-negative integer."_s.arg(raw));
        return false;
    }
    out = idx;
    return true;
}

std::optional<AccountMatch> resolveAccountOrError(
    const AccountList& accounts, QStringView selector,
    const ParsedCommandArgs& args, Output& output, ExitCode& error_code)
{
    std::optional<AccountType> type_filter;
    std::optional<int> index_filter;
    if (!parseOptionalTypeFilter(args, output, type_filter) ||
        !parseOptionalIndexFilter(args, output, index_filter))
    {
        error_code = ExitCode::UsageError;
        return std::nullopt;
    }
    const auto match =
        accounts.resolveAccount(selector, type_filter, index_filter);
    if (match)
    {
        return match.value();
    }
    switch (match.error().kind)
    {
        case AccountLookupError::NotFound:
            error_code = ExitCode::NotFound;
            break;
        case AccountLookupError::InvalidSelector:
        case AccountLookupError::Ambiguous:
            error_code = ExitCode::UsageError;
            break;
    }
    output.writeError(error_code, match.error().message);
    return std::nullopt;
}

ExitCode exitCodeForAccountTaskState(AccountTaskState state) noexcept
{
    switch (state)
    {
        case AccountTaskState::STATE_OFFLINE:
            return ExitCode::NetworkFailure;
        case AccountTaskState::STATE_DISABLED:
        case AccountTaskState::STATE_FAILED_SOFT:
        case AccountTaskState::STATE_FAILED_HARD:
        case AccountTaskState::STATE_FAILED_GONE:
            return ExitCode::AuthFailure;
        case AccountTaskState::STATE_CREATED:
        case AccountTaskState::STATE_WORKING:
        case AccountTaskState::STATE_SUCCEEDED:
            return ExitCode::GeneralFailure;
    }
    return ExitCode::GeneralFailure;
}

bool hasUrlSchemePrefix(QStringView text)
{
    static const QRegularExpression scheme_matcher(
        QRegularExpression::anchoredPattern(
            u"([a-zA-Z][a-zA-Z0-9+.-]+)://.*"_s));
    return scheme_matcher.matchView(text).hasMatch();
}

QString resolveUserFilePath(const QString& input, const QString& original_cwd)
{
    if (input.trimmed().isEmpty() || hasUrlSchemePrefix(input))
    {
        return input;
    }
    if (!original_cwd.isEmpty() && QFileInfo(input).isRelative())
    {
        return QDir(original_cwd).filePath(input);
    }
    return input;
}

ExitCode exitCodeForSkinLoadError(const QString& resolved_path)
{
    if (resolved_path.trimmed().isEmpty())
    {
        return ExitCode::UsageError;
    }
    QString local_path;
    if (hasUrlSchemePrefix(resolved_path))
    {
        const QUrl url(resolved_path);
        if (!url.isValid() || !url.isLocalFile())
        {
            return ExitCode::UsageError;
        }
        local_path = url.toLocalFile();
        if (local_path.isEmpty())
        {
            return ExitCode::UsageError;
        }
    }
    else
    {
        local_path = resolved_path;
    }

    const QFileInfo info(local_path);
    if (!info.exists())
    {
        return ExitCode::NotFound;
    }
    if (info.isFile() && !info.isReadable())
    {
        return ExitCode::GeneralFailure;
    }
    return ExitCode::UsageError;
}

class AccountCommandBase : public Command
{
    Q_OBJECT

public:
    explicit AccountCommandBase(AccountList* accounts_override = nullptr,
                                QObject* parent = nullptr)
        : Command(parent), m_accounts_override(accounts_override)
    {
    }

    [[nodiscard]] QString group() const override { return u"account"_s; }

protected:
    AccountList* resolveAccountsOrFail(const Context& context)
    {
        if (!context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return nullptr;
        }
        AccountList* accounts =
            resolveAccountList(context, m_accounts_override);
        if (!accounts)
        {
            finish(ExitCode::GeneralFailure);
            return nullptr;
        }
        return accounts;
    }

    AccountList* m_accounts_override = nullptr;
};

class AccountListCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    using AccountCommandBase::AccountCommandBase;

    [[nodiscard]] QString action() const override { return u"list"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"List configured accounts"_s;
    }
    [[nodiscard]] QList<OptionSpec> options() const override
    {
        return {
            {u"type"_s, u't', u"type"_s,
             u"Filter by account type (msa, offline, authlib-injector)"_s,
             false},
        };
    }
    [[nodiscard]] bool changesData() const noexcept override { return false; }

    void start(const Context& context) override
    {
        AccountList* accounts = resolveAccountsOrFail(context);
        if (!accounts)
        {
            return;
        }

        std::optional<AccountType> type_filter;
        if (!parseOptionalTypeFilter(context.m_args, *context.m_output,
                                     type_filter))
        {
            finish(ExitCode::UsageError);
            return;
        }

        const MinecraftAccountPtr default_acct = accounts->defaultAccount();
        if (context.m_output->isJson())
        {
            QJsonArray items;
            for (int i = 0; i < accounts->count(); ++i)
            {
                const MinecraftAccountPtr acct = accounts->at(i);
                if (type_filter && acct->accountData()->type != *type_filter)
                {
                    continue;
                }
                items.append(accountToJson(acct, acct == default_acct, i));
            }
            context.m_output->writeJson(items);
        }
        else
        {
            for (int i = 0; i < accounts->count(); ++i)
            {
                const MinecraftAccountPtr acct = accounts->at(i);
                if (type_filter && acct->accountData()->type != *type_filter)
                {
                    continue;
                }
                const QString marker =
                    (acct == default_acct) ? u"*"_s : u"-"_s;
                const QString id =
                    acct->profileId().isEmpty() ? u"-"_s : acct->profileId();
                context.m_output->writeLine(
                    u"%1\t%2\t%3\t%4\t%5\t%6"_s.arg(
                        QString::number(i), marker, accountLabel(acct),
                        acct->typeString(), id,
                        QString(accountStateName(acct->accountState()))));
            }
        }

        finish(ExitCode::Success);
    }
};

class AccountAddOfflineCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    using AccountCommandBase::AccountCommandBase;

    [[nodiscard]] QString action() const override { return u"add-offline"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"Add an offline account"_s;
    }
    [[nodiscard]] QList<ArgSpec> arguments() const override
    {
        return {
            {u"username"_s, u"Offline player username"_s, true, false},
        };
    }
    [[nodiscard]] QList<OptionSpec> options() const override
    {
        return {
            {u"ignore-username-rules"_s, QChar(), QString(),
             u"Allow usernames outside standard Minecraft username rules"_s,
             false},
        };
    }
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override
    {
        AccountList* accounts = resolveAccountsOrFail(context);
        if (!accounts)
        {
            return;
        }
        if (context.m_args.m_positional.isEmpty())
        {
            context.m_output->writeError(
                ExitCode::UsageError,
                u"Missing required argument 'username'."_s);
            finish(ExitCode::UsageError);
            return;
        }

        const QString& username = context.m_args.m_positional.first();
        const bool ignore_rules =
            context.m_args.hasOption(u"ignore-username-rules"_s);

        for (const QChar ch : username)
        {
            const char16_t code = ch.unicode();
            if (code < 0x20 || code == 0x7F)
            {
                context.m_output->writeError(
                    ExitCode::UsageError,
                    u"Username cannot contain control characters."_s);
                finish(ExitCode::UsageError);
                return;
            }
        }

        const Result<> validation =
            MinecraftAccount::validateOfflineUsername(username, ignore_rules);
        if (!validation)
        {
            context.m_output->writeError(ExitCode::UsageError,
                                         validation.error());
            finish(ExitCode::UsageError);
            return;
        }

        if (!accounts->drmCheck())
        {
            context.m_output->writeError(
                ExitCode::AuthFailure,
                u"You must add a Microsoft account that owns Minecraft before "
                "you can add an offline account."_s);
            finish(ExitCode::AuthFailure);
            return;
        }

        const auto added = accounts->addOfflineAccount(username, ignore_rules);
        if (!added)
        {
            context.m_output->writeError(ExitCode::GeneralFailure,
                                         added.error());
            finish(ExitCode::GeneralFailure);
            return;
        }

        const MinecraftAccountPtr account = added.value();
        const bool is_default = (accounts->defaultAccount() == account);
        if (context.m_output->isJson())
        {
            context.m_output->writeJson(accountToJson(
                account, is_default, findAccountIndex(*accounts, account)));
        }
        else
        {
            context.m_output->writeLine(
                u"Added offline account %1 (%2)."_s.arg(accountLabel(account),
                                                        account->profileId()));
        }
        finish(ExitCode::Success);
    }
};

class AccountRemoveCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    using AccountCommandBase::AccountCommandBase;

    [[nodiscard]] QString action() const override { return u"remove"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"Remove an account"_s;
    }
    [[nodiscard]] QList<ArgSpec> arguments() const override
    {
        return {
            {u"account"_s, u"Profile name, profile ID, or display name"_s, true,
             false},
        };
    }
    [[nodiscard]] QList<OptionSpec> options() const override
    {
        return {
            {u"type"_s, u't', u"type"_s,
             u"Filter by account type (msa, offline, authlib-injector)"_s,
             false},
            {u"index"_s, QChar(), u"index"_s,
             u"Select a matching account by its index from 'account list'"_s,
             false},
            {u"yes"_s, u'y', QString(), u"Confirm removing the account"_s,
             false},
        };
    }
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override
    {
        AccountList* accounts = resolveAccountsOrFail(context);
        if (!accounts)
        {
            return;
        }
        if (context.m_args.m_positional.isEmpty())
        {
            context.m_output->writeError(
                ExitCode::UsageError, u"Missing required argument 'account'."_s);
            finish(ExitCode::UsageError);
            return;
        }

        ExitCode lookup_err = ExitCode::NotFound;
        const auto match = resolveAccountOrError(
            *accounts, context.m_args.m_positional.first(), context.m_args,
            *context.m_output, lookup_err);
        if (!match)
        {
            finish(lookup_err);
            return;
        }

        const bool was_default =
            (accounts->defaultAccount() == match->account);
        const QJsonObject account_json =
            accountToJson(match->account, was_default, match->row);

        if (!context.m_args.hasOption(u"yes"_s))
        {
            QJsonObject details;
            details.insert(u"requiredFlag"_s, u"--yes"_s);
            details.insert(u"account"_s, account_json);
            context.m_output->writeError(
                ExitCode::UserActionNeeded,
                u"Removing account '%1' requires --yes."_s.arg(
                    accountLabel(match->account)),
                details);
            finish(ExitCode::UserActionNeeded);
            return;
        }

        const QString label = accountLabel(match->account);
        const QString type_str = match->account->typeString();
        if (!accounts->removeAccountAt(match->row) ||
            !accounts->lastSaveSucceeded())
        {
            context.m_output->writeError(ExitCode::GeneralFailure,
                                         u"Failed to remove the account."_s);
            finish(ExitCode::GeneralFailure);
            return;
        }

        if (context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"removed"_s, true);
            obj.insert(u"wasDefault"_s, was_default);
            obj.insert(u"account"_s, account_json);
            context.m_output->writeJson(obj);
        }
        else
        {
            context.m_output->writeLine(
                u"Removed account %1 (%2)."_s.arg(label, type_str));
        }
        finish(ExitCode::Success);
    }
};

class AccountSetDefaultCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    using AccountCommandBase::AccountCommandBase;

    [[nodiscard]] QString action() const override { return u"set-default"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"Set the default account"_s;
    }
    [[nodiscard]] QList<ArgSpec> arguments() const override
    {
        return {
            {u"account"_s, u"Profile name, profile ID, or display name"_s, true,
             false},
        };
    }
    [[nodiscard]] QList<OptionSpec> options() const override
    {
        return {
            {u"type"_s, u't', u"type"_s,
             u"Filter by account type (msa, offline, authlib-injector)"_s,
             false},
            {u"index"_s, QChar(), u"index"_s,
             u"Select a matching account by its index from 'account list'"_s,
             false},
        };
    }
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override
    {
        AccountList* accounts = resolveAccountsOrFail(context);
        if (!accounts)
        {
            return;
        }
        if (context.m_args.m_positional.isEmpty())
        {
            context.m_output->writeError(
                ExitCode::UsageError, u"Missing required argument 'account'."_s);
            finish(ExitCode::UsageError);
            return;
        }

        ExitCode lookup_err = ExitCode::NotFound;
        const auto match = resolveAccountOrError(
            *accounts, context.m_args.m_positional.first(), context.m_args,
            *context.m_output, lookup_err);
        if (!match)
        {
            finish(lookup_err);
            return;
        }

        accounts->setDefaultAccount(match->account);
        if (!accounts->lastSaveSucceeded())
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Failed to save the default account."_s);
            finish(ExitCode::GeneralFailure);
            return;
        }

        if (context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"defaultAccount"_s,
                       accountToJson(match->account, true, match->row));
            context.m_output->writeJson(obj);
        }
        else
        {
            context.m_output->writeLine(
                u"Default account set to %1 (%2)."_s.arg(
                    accountLabel(match->account),
                    match->account->typeString()));
        }
        finish(ExitCode::Success);
    }
};

class AccountClearDefaultCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    using AccountCommandBase::AccountCommandBase;

    [[nodiscard]] QString action() const override { return u"clear-default"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"Clear the default account"_s;
    }
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override
    {
        AccountList* accounts = resolveAccountsOrFail(context);
        if (!accounts)
        {
            return;
        }

        accounts->setDefaultAccount(nullptr);
        if (!accounts->lastSaveSucceeded())
        {
            context.m_output->writeError(
                ExitCode::GeneralFailure,
                u"Failed to save the account list."_s);
            finish(ExitCode::GeneralFailure);
            return;
        }

        if (context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"defaultAccount"_s, QJsonValue::Null);
            context.m_output->writeJson(obj);
        }
        else
        {
            context.m_output->writeLine(u"Cleared default account."_s);
        }
        finish(ExitCode::Success);
    }
};

class AccountUploadSkinCommand : public AccountCommandBase
{
    Q_OBJECT

public:
    explicit AccountUploadSkinCommand(AccountList* accounts_override = nullptr,
                                      QObject* parent = nullptr)
        : AccountCommandBase(accounts_override, parent),
          m_interrupt_watcher(this)
    {
        connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
                &AccountUploadSkinCommand::onInterrupted);
    }

    ~AccountUploadSkinCommand() override { cleanup(); }

    [[nodiscard]] QString action() const override { return u"upload-skin"_s; }
    [[nodiscard]] QString summary() const override
    {
        return u"Upload a skin PNG for a Microsoft account"_s;
    }
    [[nodiscard]] QList<ArgSpec> arguments() const override
    {
        return {
            {u"file"_s, u"Path or file:// URL to a PNG skin image"_s, true,
             false},
        };
    }
    [[nodiscard]] QList<OptionSpec> options() const override
    {
        return {
            {u"account"_s, u'a', u"account"_s,
             u"Target account (defaults to the default account)"_s, false},
            {u"type"_s, u't', u"type"_s,
             u"Filter account lookup by type (msa, offline, authlib-injector)"_s,
             false},
            {u"index"_s, QChar(), u"index"_s,
             u"Select a matching account by its index from 'account list'"_s,
             false},
            {u"model"_s, u'm', u"variant"_s,
             u"Skin model variant: classic (steve) or slim (alex)"_s, false},
        };
    }
    [[nodiscard]] bool changesData() const noexcept override { return true; }

    void start(const Context& context) override
    {
        m_accounts = resolveAccountsOrFail(context);
        if (!m_accounts)
        {
            return;
        }
        m_output = context.m_output;

        if (context.m_args.m_positional.isEmpty())
        {
            m_output->writeError(ExitCode::UsageError,
                                 u"Missing required argument 'file'."_s);
            finish(ExitCode::UsageError);
            return;
        }

        if (!parseModelOption(context.m_args) ||
            !resolveTargetAccount(context.m_args) ||
            !loadValidatedSkin(context))
        {
            return;
        }

        prepareAuthAndUpload(context);
    }

private Q_SLOTS:
    void onRefreshFinished()
    {
        if (m_aborted)
        {
            return;
        }
        AccountTask* task = m_refresh_task.data();
        m_refresh_task.clear();
        if (!task || !task->wasSuccessful())
        {
            const ExitCode code =
                task ? exitCodeForAccountTaskState(task->taskState())
                     : ExitCode::AuthFailure;
            const QString reason =
                (task && !task->failReason().isEmpty())
                    ? task->failReason()
                    : u"Failed to refresh account before uploading skin."_s;
            cleanup();
            m_output->writeError(code, reason);
            finish(code);
            return;
        }
        if (m_account->accessToken().isEmpty() || !m_account->hasProfile() ||
            !m_account->ownsMinecraft())
        {
            cleanup();
            m_output->writeError(
                ExitCode::AuthFailure,
                u"Account does not have an active Minecraft profile."_s);
            finish(ExitCode::AuthFailure);
            return;
        }
        startUpload();
    }

    void onUploadFinished()
    {
        if (m_aborted)
        {
            return;
        }
        const auto upload = std::move(m_upload_task);
        cleanup();
        if (!upload || !upload->wasSuccessful())
        {
            const ExitCode code = exitCodeForUploadFailure(upload.get());
            const QString reason =
                (upload && !upload->failReason().isEmpty())
                    ? upload->failReason()
                    : u"Failed to upload skin."_s;
            m_output->writeError(code, reason);
            finish(code);
            return;
        }

        const QString model_name =
            ProfileServiceAction::skinModelName(m_model);
        if (m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"uploaded"_s, true);
            obj.insert(u"model"_s, model_name);
            obj.insert(u"account"_s,
                       accountToJson(m_account,
                                     m_accounts->defaultAccount() == m_account,
                                     findAccountIndex(*m_accounts, m_account)));
            m_output->writeJson(obj);
        }
        else
        {
            m_output->writeLine(
                u"Uploaded %1 skin for %2."_s.arg(model_name,
                                                  accountLabel(m_account)));
        }
        finish(ExitCode::Success);
    }

    void onInterrupted()
    {
        if (m_aborted)
        {
            return;
        }
        m_aborted = true;
        cleanup();
        QJsonObject details;
        details.insert(u"reason"_s, u"cancelled"_s);
        m_output->writeError(ExitCode::GeneralFailure,
                             u"Skin upload cancelled."_s, details);
        finish(ExitCode::GeneralFailure);
    }

private:
    static ExitCode exitCodeForUploadFailure(
        const ProfileServiceAction* upload) noexcept
    {
        if (!upload)
        {
            return ExitCode::GeneralFailure;
        }
        const int http_status = upload->httpStatusCode();
        if (http_status == 401 || http_status == 403)
        {
            return ExitCode::AuthFailure;
        }
        if (http_status >= 400 && http_status < 500 && http_status != 408 &&
            http_status != 429)
        {
            return ExitCode::GeneralFailure;
        }
        if (upload->networkError() != QNetworkReply::NoError ||
            http_status == 408 || http_status == 429 || http_status >= 500)
        {
            return ExitCode::NetworkFailure;
        }
        return ExitCode::GeneralFailure;
    }

    bool parseModelOption(const ParsedCommandArgs& args)
    {
        m_model = ProfileServiceAction::SkinModel::Steve;
        if (!args.hasOption(u"model"_s))
        {
            return true;
        }
        const auto parsed =
            ProfileServiceAction::parseSkinModel(args.optionValue(u"model"_s));
        if (!parsed)
        {
            m_output->writeError(ExitCode::UsageError, parsed.error());
            finish(ExitCode::UsageError);
            return false;
        }
        m_model = parsed.value();
        return true;
    }

    bool resolveTargetAccount(const ParsedCommandArgs& args)
    {
        if (!args.hasOption(u"account"_s))
        {
            if (args.hasOption(u"type"_s))
            {
                m_output->writeError(ExitCode::UsageError,
                                     u"Option '--type' requires '--account'."_s);
                finish(ExitCode::UsageError);
                return false;
            }
            if (args.hasOption(u"index"_s))
            {
                m_output->writeError(
                    ExitCode::UsageError,
                    u"Option '--index' requires '--account'."_s);
                finish(ExitCode::UsageError);
                return false;
            }
            m_account = m_accounts->defaultAccount();
            if (!m_account)
            {
                m_output->writeError(
                    ExitCode::NotFound,
                    u"No default account set. Specify --account or set a "
                    "default account."_s);
                finish(ExitCode::NotFound);
                return false;
            }
        }
        else
        {
            ExitCode lookup_err = ExitCode::NotFound;
            const auto match = resolveAccountOrError(
                *m_accounts, args.optionValue(u"account"_s), args, *m_output,
                lookup_err);
            if (!match)
            {
                finish(lookup_err);
                return false;
            }
            m_account = match->account;
        }

        if (m_account->isOffline())
        {
            m_output->writeError(
                ExitCode::UsageError,
                u"Cannot upload a skin for an offline account."_s);
            finish(ExitCode::UsageError);
            return false;
        }
        if (!m_account->isMSA())
        {
            m_output->writeError(
                ExitCode::UsageError,
                u"Skin upload is only supported for Microsoft accounts."_s);
            finish(ExitCode::UsageError);
            return false;
        }
        return true;
    }

    bool loadValidatedSkin(const Context& context)
    {
        const QString resolved_path = resolveUserFilePath(
            context.m_args.m_positional.first(), context.m_original_cwd);
        const auto skin_bytes = ProfileServiceAction::loadSkinFile(resolved_path);
        if (!skin_bytes)
        {
            const ExitCode code = exitCodeForSkinLoadError(resolved_path);
            m_output->writeError(code, skin_bytes.error());
            finish(code);
            return false;
        }
        m_skin_bytes = skin_bytes.value();
        return true;
    }

    void prepareAuthAndUpload(const Context& context)
    {
        const bool has_refresh_token =
            !m_account->accountData()->msaToken.refresh_token.isEmpty();
        const bool has_access_token = !m_account->accessToken().isEmpty();
        if (!has_access_token && !has_refresh_token)
        {
            m_output->writeError(
                ExitCode::AuthFailure,
                u"Account session has expired; sign in again with 'polymc "
                "account add-microsoft'."_s);
            finish(ExitCode::AuthFailure);
            return;
        }

        if (has_refresh_token &&
            (m_account->shouldRefresh() || !has_access_token))
        {
            const bool supports_msa =
                context.m_app &&
                (context.m_app->capabilities() & Application::SupportsMSA);
            if (!supports_msa)
            {
                m_output->writeError(
                    ExitCode::AuthFailure,
                    u"Microsoft authentication is not available to refresh "
                    "this account."_s);
                finish(ExitCode::AuthFailure);
                return;
            }
            m_interrupt_watcher.install();
            m_refresh_task = m_account->refresh();
            if (!m_refresh_task)
            {
                cleanup();
                m_output->writeError(
                    ExitCode::AuthFailure,
                    u"Failed to start account refresh before uploading skin."_s);
                finish(ExitCode::AuthFailure);
                return;
            }
            connect(m_refresh_task.data(), &Task::finished, this,
                    &AccountUploadSkinCommand::onRefreshFinished);
            m_refresh_task->start();
            return;
        }

        if (!m_account->hasProfile() || !m_account->ownsMinecraft())
        {
            m_output->writeError(
                ExitCode::AuthFailure,
                u"Account does not have a Minecraft profile."_s);
            finish(ExitCode::AuthFailure);
            return;
        }

        m_interrupt_watcher.install();
        startUpload();
    }

    void startUpload()
    {
        m_upload_task = ProfileServiceAction::uploadSkin(
            m_account->accessToken(), m_skin_bytes, m_model);
        connect(m_upload_task.get(), &Task::finished, this,
                &AccountUploadSkinCommand::onUploadFinished);
        m_upload_task->start();
    }

    void cleanup()
    {
        m_interrupt_watcher.uninstall();
        if (m_refresh_task)
        {
            m_refresh_task->disconnect(this);
            if (m_refresh_task->isRunning())
            {
                m_refresh_task->abort();
            }
            m_refresh_task.clear();
        }
        if (m_upload_task)
        {
            m_upload_task->disconnect(this);
            if (m_upload_task->isRunning())
            {
                m_upload_task->abort();
            }
            m_upload_task.reset();
        }
    }

    AccountList* m_accounts = nullptr;
    Output* m_output = nullptr;
    MinecraftAccountPtr m_account;
    QByteArray m_skin_bytes;
    ProfileServiceAction::SkinModel m_model =
        ProfileServiceAction::SkinModel::Steve;
    QPointer<AccountTask> m_refresh_task;
    unique_qobject_ptr<ProfileServiceAction> m_upload_task;
    InterruptWatcher m_interrupt_watcher;
    bool m_aborted = false;
};

}  // namespace AccountDetail

#ifndef Q_OS_WIN
struct InterruptWatcher::SavedSignals
{
    struct sigaction m_sigint{};
    struct sigaction m_sigterm{};
};
#endif

InterruptWatcher::InterruptWatcher(QObject* parent) : QObject(parent)
{
}

InterruptWatcher::~InterruptWatcher()
{
    uninstall();
}

bool InterruptWatcher::install()
{
    if (m_installed)
    {
        return true;
    }

#ifndef Q_OS_WIN
    QMutexLocker locker(&AccountDetail::g_interrupt_mutex);
    if (AccountDetail::g_interrupt_in_use)
    {
        return false;
    }

    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0)
    {
        return false;
    }
    if (!AccountDetail::setFdFlags(fds[0]) ||
        !AccountDetail::setFdFlags(fds[1]))
    {
        ::close(fds[0]);
        ::close(fds[1]);
        return false;
    }

    AccountDetail::g_interrupt_write_fd = static_cast<sig_atomic_t>(fds[1]);

    auto saved = std::make_unique<SavedSignals>();
    struct sigaction action{};
    action.sa_handler = &AccountDetail::posixInterruptSignalHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;

    if (::sigaction(SIGINT, &action, &saved->m_sigint) != 0)
    {
        AccountDetail::g_interrupt_write_fd = -1;
        ::close(fds[0]);
        ::close(fds[1]);
        return false;
    }
    if (::sigaction(SIGTERM, &action, &saved->m_sigterm) != 0)
    {
        ::sigaction(SIGINT, &saved->m_sigint, nullptr);
        AccountDetail::g_interrupt_write_fd = -1;
        ::close(fds[0]);
        ::close(fds[1]);
        return false;
    }

    AccountDetail::g_interrupt_in_use = true;
    m_read_fd = fds[0];
    m_write_fd = fds[1];
    m_saved_signals = std::move(saved);
    m_notifier = new QSocketNotifier(m_read_fd, QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this,
            &InterruptWatcher::onPipeReadable);
    m_installed = true;
    return true;
#else
    {
        QMutexLocker locker(&AccountDetail::g_win_interrupt_mutex);
        if (AccountDetail::g_win_interrupt_target)
        {
            return false;
        }
        AccountDetail::g_win_interrupt_target = this;
    }
    if (!SetConsoleCtrlHandler(&AccountDetail::winConsoleCtrlHandler, TRUE))
    {
        QMutexLocker locker(&AccountDetail::g_win_interrupt_mutex);
        if (AccountDetail::g_win_interrupt_target == this)
        {
            AccountDetail::g_win_interrupt_target = nullptr;
        }
        return false;
    }
    m_installed = true;
    return true;
#endif
}

void InterruptWatcher::uninstall()
{
    if (!m_installed)
    {
        return;
    }
    m_installed = false;

#ifndef Q_OS_WIN
    QMutexLocker locker(&AccountDetail::g_interrupt_mutex);
    AccountDetail::g_interrupt_write_fd = -1;
    if (m_saved_signals)
    {
        ::sigaction(SIGINT, &m_saved_signals->m_sigint, nullptr);
        ::sigaction(SIGTERM, &m_saved_signals->m_sigterm, nullptr);
        m_saved_signals.reset();
    }
    AccountDetail::g_interrupt_in_use = false;
    if (m_notifier)
    {
        m_notifier->setEnabled(false);
        delete m_notifier;
        m_notifier = nullptr;
    }
    if (m_read_fd >= 0)
    {
        ::close(m_read_fd);
        m_read_fd = -1;
    }
    if (m_write_fd >= 0)
    {
        ::close(m_write_fd);
        m_write_fd = -1;
    }
#else
    SetConsoleCtrlHandler(&AccountDetail::winConsoleCtrlHandler, FALSE);
    QMutexLocker locker(&AccountDetail::g_win_interrupt_mutex);
    if (AccountDetail::g_win_interrupt_target == this)
    {
        AccountDetail::g_win_interrupt_target = nullptr;
    }
#endif
}

#ifndef Q_OS_WIN
void InterruptWatcher::onPipeReadable()
{
    if (m_notifier)
    {
        m_notifier->setEnabled(false);
    }
    unsigned char buffer[16];
    while (m_read_fd >= 0)
    {
        const ssize_t n = ::read(m_read_fd, buffer, sizeof(buffer));
        if (n > 0)
        {
            continue;
        }
        if (n == -1 && errno == EINTR)
        {
            continue;
        }
        break;
    }
    uninstall();
    Q_EMIT interrupted();
}
#else
void InterruptWatcher::onWinCtrlEvent()
{
    uninstall();
    Q_EMIT interrupted();
}
#endif

AccountAddMicrosoftCommand::AccountAddMicrosoftCommand(
    AccountList* accounts_override, QObject* parent)
    : Command(parent),
      m_accounts_override(accounts_override),
      m_interrupt_watcher(this)
{
    m_timeout_timer.setSingleShot(true);
    connect(&m_timeout_timer, &QTimer::timeout, this,
            &AccountAddMicrosoftCommand::onTimeout);
    connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
            &AccountAddMicrosoftCommand::onInterrupted);
}

AccountAddMicrosoftCommand::~AccountAddMicrosoftCommand()
{
    cleanup();
}

QString AccountAddMicrosoftCommand::group() const
{
    return u"account"_s;
}

QString AccountAddMicrosoftCommand::action() const
{
    return u"add-microsoft"_s;
}

QString AccountAddMicrosoftCommand::summary() const
{
    return u"Add a Microsoft account using device-code sign-in"_s;
}

QString AccountAddMicrosoftCommand::description() const
{
    return u"Sign in with Microsoft OAuth device-code flow. Prints the "
           "verification URL and user code on stderr (as a single-line JSON "
           "object under --json), then polls until sign-in finishes, times "
           "out, or is cancelled with Ctrl+C."_s;
}

QList<OptionSpec> AccountAddMicrosoftCommand::options() const
{
    return {
        {u"timeout"_s, QChar(), u"seconds"_s,
         u"Maximum time in seconds to wait for sign-in (1-86400)"_s, false},
    };
}

bool AccountAddMicrosoftCommand::changesData() const noexcept
{
    return true;
}

void AccountAddMicrosoftCommand::start(const Context& context)
{
    if (!context.m_output)
    {
        finish(ExitCode::GeneralFailure);
        return;
    }
    AccountList* accounts =
        AccountDetail::resolveAccountList(context, m_accounts_override);
    if (!accounts)
    {
        finish(ExitCode::GeneralFailure);
        return;
    }
    if (context.m_output->isQuiet())
    {
        context.m_output->writeError(
            ExitCode::UsageError,
            u"Cannot use --quiet with 'account add-microsoft' because the "
            "verification URL and user code must be displayed."_s);
        finish(ExitCode::UsageError);
        return;
    }

    int timeout_ms = 0;
    if (context.m_args.hasOption(u"timeout"_s))
    {
        const QString raw = context.m_args.optionValue(u"timeout"_s).trimmed();
        bool ok = false;
        const qint64 secs = raw.toLongLong(&ok);
        if (!ok || secs <= 0 || secs > AccountDetail::k_max_timeout_seconds)
        {
            context.m_output->writeError(
                ExitCode::UsageError,
                u"Invalid timeout '%1'. Expected an integer between 1 and %2 "
                "seconds."_s.arg(raw).arg(
                    AccountDetail::k_max_timeout_seconds));
            finish(ExitCode::UsageError);
            return;
        }
        timeout_ms = static_cast<int>(secs * 1000);
    }

    const bool supports_msa =
        context.m_app &&
        (context.m_app->capabilities() & Application::SupportsMSA);
    if (!supports_msa)
    {
        context.m_output->writeError(
            ExitCode::AuthFailure,
            u"Microsoft authentication is not available (no MSA client ID "
            "configured)."_s);
        finish(ExitCode::AuthFailure);
        return;
    }

    MinecraftAccountPtr account = MinecraftAccount::createBlankMSA();
    AccountTask* task = account->loginMSA();
    if (!task)
    {
        context.m_output->writeError(
            ExitCode::AuthFailure,
            u"Failed to start Microsoft sign-in."_s);
        finish(ExitCode::AuthFailure);
        return;
    }

    attachLoginTask(context.m_output, accounts, std::move(account), task,
                    timeout_ms);
    if (!m_output->isJson())
    {
        m_output->writeStatus(u"Starting Microsoft device-code sign-in..."_s);
    }
    task->start();
}

void AccountAddMicrosoftCommand::attachLoginTask(Output* output,
                                                 AccountList* accounts,
                                                 MinecraftAccountPtr account,
                                                 AccountTask* task,
                                                 int timeout_ms)
{
    if (!task)
    {
        return;
    }
    m_output = output;
    m_accounts = accounts;
    m_account = std::move(account);
    m_login_task = task;
    m_aborted = false;

    connect(task, &AccountTask::showVerificationUriAndCode, this,
            &AccountAddMicrosoftCommand::onVerificationUriAndCode);
    connect(task, &Task::finished, this,
            &AccountAddMicrosoftCommand::onLoginFinished);

    m_interrupt_watcher.install();
    if (timeout_ms > 0)
    {
        m_timeout_timer.start(timeout_ms);
    }
}

void AccountAddMicrosoftCommand::onVerificationUriAndCode(const QUrl& uri,
                                                          const QString& code,
                                                          int expires_in)
{
    if (m_aborted || !m_output)
    {
        return;
    }
    if (m_output->isJson())
    {
        const QJsonObject event =
            deviceCodeEventToJson(uri, code, expires_in);
        m_output->writeStatus(QString::fromUtf8(
            QJsonDocument(event).toJson(QJsonDocument::Compact)));
        return;
    }

    const QUrl complete_url = MSAOAuth::buildVerificationUrl(uri, code);
    if (complete_url != uri)
    {
        m_output->writeStatus(u"Open %1"_s.arg(complete_url.toString()));
        m_output->writeStatus(
            u"Or visit %1 and enter code: %2"_s.arg(uri.toString(), code));
    }
    else
    {
        m_output->writeStatus(
            u"Open %1 and enter code: %2"_s.arg(uri.toString(), code));
    }
    if (expires_in > 0)
    {
        m_output->writeStatus(
            u"Code expires in %1 seconds. Press Ctrl+C to cancel."_s.arg(
                expires_in));
    }
    else
    {
        m_output->writeStatus(u"Press Ctrl+C to cancel."_s);
    }
}

void AccountAddMicrosoftCommand::onLoginFinished()
{
    if (m_aborted || !m_output)
    {
        return;
    }
    AccountTask* task = m_login_task.data();
    m_login_task.clear();
    cleanup();

    if (!task || !task->wasSuccessful())
    {
        const ExitCode code =
            task ? AccountDetail::exitCodeForAccountTaskState(task->taskState())
                 : ExitCode::AuthFailure;
        const QString reason =
            (task && !task->failReason().isEmpty())
                ? task->failReason()
                : u"Microsoft sign-in failed."_s;
        m_output->writeError(code, reason);
        finish(code);
        return;
    }

    if (!m_accounts)
    {
        m_output->writeError(ExitCode::GeneralFailure,
                             u"Account list is not available."_s);
        finish(ExitCode::GeneralFailure);
        return;
    }

    m_accounts->addAccount(m_account);
    if (m_accounts->count() == 1)
    {
        m_accounts->setDefaultAccount(m_account);
    }
    if (!m_accounts->lastSaveSucceeded())
    {
        m_output->writeError(
            ExitCode::GeneralFailure,
            u"Signed in, but failed to save the account list."_s);
        finish(ExitCode::GeneralFailure);
        return;
    }

    const bool is_default = (m_accounts->defaultAccount() == m_account);
    if (m_output->isJson())
    {
        m_output->writeJson(accountToJson(
            m_account, is_default,
            AccountDetail::findAccountIndex(*m_accounts, m_account)));
    }
    else
    {
        m_output->writeLine(u"Added Microsoft account %1."_s.arg(
            AccountDetail::accountLabel(m_account)));
    }
    finish(ExitCode::Success);
}

void AccountAddMicrosoftCommand::onTimeout()
{
    if (m_aborted || !m_output)
    {
        return;
    }
    m_aborted = true;
    cleanup();
    QJsonObject details;
    details.insert(u"reason"_s, u"timeout"_s);
    m_output->writeError(ExitCode::AuthFailure,
                         u"Microsoft sign-in timed out."_s, details);
    finish(ExitCode::AuthFailure);
}

void AccountAddMicrosoftCommand::onInterrupted()
{
    if (m_aborted || !m_output)
    {
        return;
    }
    m_aborted = true;
    cleanup();
    QJsonObject details;
    details.insert(u"reason"_s, u"cancelled"_s);
    m_output->writeError(ExitCode::AuthFailure,
                         u"Microsoft sign-in cancelled."_s, details);
    finish(ExitCode::AuthFailure);
}

void AccountAddMicrosoftCommand::cleanup()
{
    m_timeout_timer.stop();
    m_interrupt_watcher.uninstall();
    if (m_login_task)
    {
        m_login_task->disconnect(this);
        if (m_login_task->isRunning())
        {
            m_login_task->abort();
        }
        m_login_task.clear();
    }
}

QJsonObject accountToJson(const MinecraftAccountPtr& account, bool is_default,
                          int index)
{
    QJsonObject obj;
    const AccountData* data = account->accountData();
    if (index >= 0)
    {
        obj.insert(u"index"_s, index);
    }
    obj.insert(u"profileId"_s, account->profileId());
    obj.insert(u"profileName"_s, data->minecraftProfile.name);
    obj.insert(u"displayName"_s, account->accountDisplayString());
    obj.insert(u"type"_s, account->typeString());
    if (data->type == AccountType::AuthlibInjector &&
        !data->authlibInjectorBaseUrl.isEmpty())
    {
        obj.insert(u"authlibServer"_s, data->authlibInjectorBaseUrl);
    }
    obj.insert(u"state"_s,
               QString(AccountDetail::accountStateName(account->accountState())));
    obj.insert(u"default"_s, is_default);
    obj.insert(u"hasProfile"_s, account->hasProfile());
    obj.insert(u"ownsMinecraft"_s, account->ownsMinecraft());
    return obj;
}

QJsonObject deviceCodeEventToJson(const QUrl& verification_uri,
                                  const QString& user_code, int expires_in)
{
    const QUrl complete_url =
        MSAOAuth::buildVerificationUrl(verification_uri, user_code);
    QJsonObject obj;
    obj.insert(u"event"_s, u"device-code"_s);
    obj.insert(u"verificationUri"_s, verification_uri.toString());
    obj.insert(u"verificationUriComplete"_s, complete_url.toString());
    obj.insert(u"userCode"_s, user_code);
    obj.insert(u"expiresIn"_s, expires_in);
    return obj;
}

void registerAccountCommands(Registry& registry, AccountList* accounts_override)
{
    registry.addGroup(u"account"_s, u"Manage Minecraft accounts"_s);
    registry.add(
        std::make_unique<AccountDetail::AccountListCommand>(accounts_override));
    registry.add(
        std::make_unique<AccountAddMicrosoftCommand>(accounts_override));
    registry.add(std::make_unique<AccountDetail::AccountAddOfflineCommand>(
        accounts_override));
    registry.add(std::make_unique<AccountDetail::AccountRemoveCommand>(
        accounts_override));
    registry.add(std::make_unique<AccountDetail::AccountSetDefaultCommand>(
        accounts_override));
    registry.add(std::make_unique<AccountDetail::AccountClearDefaultCommand>(
        accounts_override));
    registry.add(std::make_unique<AccountDetail::AccountUploadSkinCommand>(
        accounts_override));
}

}  // namespace Cli

#include "AccountCommands.moc"
#include "moc_AccountCommands.cpp"
