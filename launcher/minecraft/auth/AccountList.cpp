// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "AccountList.h"
#include "Logging.h"
#include "AccountData.h"
#include "AccountTask.h"

#include <QIODevice>
#include <QFile>
#include <QByteArray>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QJsonParseError>
#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <QDebug>

#include <FileSystem.h>

#include <utility>

using namespace Qt::StringLiterals;

enum AccountListVersion
{
    MojangMSA = 3
};

namespace
{

QString accountListDescribeAmbiguous(QStringView selector,
                                     const QList<AccountMatch>& matches)
{
    QStringList descriptions;
    descriptions.reserve(matches.size());
    for (const auto& match : matches)
    {
        const AccountData* data = match.account->accountData();
        const QString name = data->minecraftProfile.name.isEmpty()
                                 ? match.account->accountDisplayString()
                                 : data->minecraftProfile.name;
        QStringList details;
        details.append(match.account->typeString());
        if (data->type == AccountType::AuthlibInjector &&
            !data->authlibInjectorBaseUrl.isEmpty())
        {
            details.append(data->authlibInjectorBaseUrl);
        }
        const QString id = match.account->profileId();
        if (!id.isEmpty())
        {
            details.append(id);
        }
        descriptions.append(u"#%1 %2 (%3)"_s.arg(match.row).arg(
            name, details.join(u", "_s)));
    }
    return AccountList::tr(
               "Account '%1' is ambiguous and matches multiple accounts: %2. "
               "Specify the profile ID, --type, or --index.")
        .arg(selector.toString(), descriptions.join(u", "_s));
}

Result<AccountMatch, AccountLookupFailure> accountListSelectMatch(
    QStringView selector, const QList<AccountMatch>& matches,
    std::optional<int> index_filter)
{
    if (index_filter)
    {
        for (const auto& match : matches)
        {
            if (match.row == *index_filter)
            {
                return match;
            }
        }
        return Unexpected(AccountLookupFailure{
            AccountLookupError::NotFound,
            AccountList::tr("Account '%1' has no match at index %2.")
                .arg(selector.toString())
                .arg(*index_filter),
        });
    }
    if (matches.size() == 1)
    {
        return matches.first();
    }
    return Unexpected(AccountLookupFailure{
        AccountLookupError::Ambiguous,
        accountListDescribeAmbiguous(selector, matches),
    });
}

std::optional<QString> backupDamagedListFile(const QString& list_path)
{
    const QFileInfo src_info(list_path);
    if (!src_info.exists() && !src_info.isSymLink() && !src_info.isJunction())
    {
        return QString();
    }

    const QDir dir = src_info.dir();
    const QString base = src_info.completeBaseName();
    const QString suffix = src_info.suffix();
    const QString ext = suffix.isEmpty() ? QString() : u"."_s + suffix;

    QString candidate;
    for (int index = 0;; ++index)
    {
        const QString name =
            index == 0 ? u"%1-damaged%2"_s.arg(base, ext)
                       : u"%1-damaged-%2%3"_s.arg(base).arg(index).arg(ext);
        candidate = dir.filePath(name);
        const QFileInfo dst_info(candidate);
        if (!dst_info.exists() && !dst_info.isSymLink() &&
            !dst_info.isJunction())
        {
            break;
        }
    }

    if (!QFile::rename(list_path, candidate))
    {
        qCWarning(lcAuth) << "Failed to rename damaged account list"
                          << list_path << "to" << candidate;
        return std::nullopt;
    }

    const QFileInfo backup_info(candidate);
    if (!backup_info.isDir() && !backup_info.isSymLink() &&
        !backup_info.isJunction())
    {
        constexpr QFileDevice::Permissions k_group_other =
            QFileDevice::ReadGroup | QFileDevice::WriteGroup |
            QFileDevice::ExeGroup | QFileDevice::ReadOther |
            QFileDevice::WriteOther | QFileDevice::ExeOther;
        const QFileDevice::Permissions current_perms =
            QFile::permissions(candidate);
        const QFileDevice::Permissions restricted_perms =
            current_perms & ~k_group_other;
        if (restricted_perms != current_perms)
        {
            QFile::setPermissions(candidate, restricted_perms);
        }
    }

    qCWarning(lcAuth) << "Renamed damaged account list" << list_path << "to"
                      << candidate;
    return candidate;
}

}  // namespace

AccountList::AccountList(QObject* parent) : QAbstractListModel(parent)
{
    m_refreshTimer = new QTimer(this);
    m_refreshTimer->setSingleShot(true);
    connect(m_refreshTimer, &QTimer::timeout, this, &AccountList::fillQueue);
    m_nextTimer = new QTimer(this);
    m_nextTimer->setSingleShot(true);
    connect(m_nextTimer, &QTimer::timeout, this, &AccountList::tryNext);
}

AccountList::~AccountList() noexcept
{
}

int AccountList::findAccountByProfileId(const QString& id) const
{
    for (int i = 0; i < count(); i++)
    {
        const MinecraftAccountPtr account = at(i);
        if (account->profileId() == id)
        {
            return i;
        }
    }
    return -1;
}

MinecraftAccountPtr AccountList::getAccountByProfileName(
    const QString& name) const
{
    for (int i = 0; i < count(); i++)
    {
        MinecraftAccountPtr account = at(i);
        if (account->profileName() == name)
        {
            return account;
        }
    }
    return nullptr;
}

MinecraftAccountPtr AccountList::getAccountByProfileId(const QString& id) const
{
    const int row = findAccountByProfileId(id);
    if (row == -1)
    {
        return nullptr;
    }
    return at(row);
}

Result<AccountType> AccountList::parseAccountType(QStringView value)
{
    const QStringView trimmed = value.trimmed();
    if (trimmed.compare("msa"_L1, Qt::CaseInsensitive) == 0 ||
        trimmed.compare("microsoft"_L1, Qt::CaseInsensitive) == 0)
    {
        return AccountType::MSA;
    }
    if (trimmed.compare("offline"_L1, Qt::CaseInsensitive) == 0)
    {
        return AccountType::Offline;
    }
    if (trimmed.compare("authlib-injector"_L1, Qt::CaseInsensitive) == 0)
    {
        return AccountType::AuthlibInjector;
    }
    return Unexpected(
        tr("Invalid account type '%1'. Expected 'msa', 'offline', or "
           "'authlib-injector'.")
            .arg(trimmed.toString()));
}

Result<AccountMatch, AccountLookupFailure> AccountList::resolveAccount(
    QStringView selector, std::optional<AccountType> type_filter,
    std::optional<int> index_filter) const
{
    const QStringView trimmed = selector.trimmed();
    if (trimmed.isEmpty())
    {
        return Unexpected(AccountLookupFailure{
            AccountLookupError::InvalidSelector,
            tr("Account identifier cannot be empty."),
        });
    }

    QList<AccountMatch> candidates;
    candidates.reserve(m_accounts.size());
    for (int i = 0; i < count(); ++i)
    {
        const MinecraftAccountPtr& account = m_accounts.at(i);
        if (type_filter && account->accountData()->type != *type_filter)
        {
            continue;
        }
        candidates.append(AccountMatch{i, account});
    }

    QString stripped_selector = trimmed.toString();
    stripped_selector.remove(u'-');
    QList<AccountMatch> id_matches;
    QList<AccountMatch> name_matches;

    for (const auto& candidate : std::as_const(candidates))
    {
        const QString profile_id = candidate.account->profileId();
        if (!profile_id.isEmpty())
        {
            QString stripped_id = profile_id;
            stripped_id.remove(u'-');
            if (profile_id == trimmed ||
                (!stripped_selector.isEmpty() &&
                 stripped_id.compare(stripped_selector, Qt::CaseInsensitive) ==
                     0))
            {
                id_matches.append(candidate);
            }
        }

        const QString profile_name =
            candidate.account->accountData()->minecraftProfile.name;
        bool matched_name =
            !profile_name.isEmpty() &&
            profile_name.compare(trimmed, Qt::CaseInsensitive) == 0;
        if (!matched_name && !candidate.account->isOffline())
        {
            const QString display = candidate.account->accountDisplayString();
            matched_name = !display.isEmpty() &&
                           display.compare(trimmed, Qt::CaseInsensitive) == 0;
        }
        if (matched_name)
        {
            name_matches.append(candidate);
        }
    }

    if (!id_matches.isEmpty())
    {
        return accountListSelectMatch(trimmed, id_matches, index_filter);
    }
    if (!name_matches.isEmpty())
    {
        return accountListSelectMatch(trimmed, name_matches, index_filter);
    }

    return Unexpected(AccountLookupFailure{
        AccountLookupError::NotFound,
        tr("Account '%1' not found.").arg(trimmed.toString()),
    });
}

const MinecraftAccountPtr AccountList::at(int i) const
{
    return MinecraftAccountPtr(m_accounts.at(i));
}

int AccountList::findMatchingAccount(const MinecraftAccountPtr& account) const
{
    const auto profile_id = account->profileId();
    if (profile_id.isEmpty())
    {
        return -1;
    }

    const auto type = account->accountData()->type;
    const auto base_url = account->accountData()->authlibInjectorBaseUrl;
    for (int i = 0; i < m_accounts.size(); i++)
    {
        const auto& existing = m_accounts[i];
        if (existing->profileId() != profile_id)
        {
            continue;
        }
        if (existing->accountData()->type != type)
        {
            continue;
        }
        if (type == AccountType::AuthlibInjector &&
            existing->accountData()->authlibInjectorBaseUrl != base_url)
        {
            continue;
        }
        return i;
    }
    return -1;
}

void AccountList::addAccount(const MinecraftAccountPtr account)
{
    // NOTE: Do not allow adding something that's already there. We shouldn't
    // let it continue because of the signal / slot connections after this.
    if (m_accounts.contains(account))
    {
        qCDebug(lcAuth) << "Tried to add account that's already on the accounts list!";
        return;
    }

    // hook up notifications for changes in the account
    connect(account.get(), &MinecraftAccount::changed, this,
            &AccountList::accountChanged);
    connect(account.get(), &MinecraftAccount::activityChanged, this,
            &AccountList::accountActivityChanged);
    if (account->isActive())
    {
        beginActivity();
    }

    // override/replace existing account with the same profileId, account type,
    // and server URL
    const int existing_row = findMatchingAccount(account);
    if (existing_row != -1)
    {
        const MinecraftAccountPtr existing_account = m_accounts[existing_row];
        qCDebug(lcAuth) << "Replacing old account with a new one with the "
                    "same profile ID, account type, and server!";

        const bool default_changed = (m_defaultAccount == existing_account);
        m_accounts[existing_row] = account;
        if (default_changed)
        {
            m_defaultAccount = account;
        }

        // disconnect all notifications for the account being replaced
        const bool was_active = existing_account->isActive();
        existing_account->disconnect(this);
        if (was_active)
        {
            Q_EMIT listActivityChanged();
            endActivity();
        }

        Q_EMIT dataChanged(
            index(existing_row),
            index(existing_row, columnCount(QModelIndex()) - 1));
        onListChanged();
        if (default_changed)
        {
            Q_EMIT defaultAccountChanged();
        }
        return;
    }

    // if we don't have this profileId yet, add the account to the end
    const int row = m_accounts.count();
    qCDebug(lcAuth) << "Inserting account at index" << row;

    beginInsertRows(QModelIndex(), row, row);
    m_accounts.append(account);
    endInsertRows();

    onListChanged();
}

Result<MinecraftAccountPtr, AccountAddFailure> AccountList::addOfflineAccount(
    const QString& username, bool ignore_username_rules)
{
    const Result<> validation =
        MinecraftAccount::validateOfflineUsername(username,
                                                  ignore_username_rules);
    if (!validation)
    {
        return Unexpected(AccountAddFailure{
            AccountAddError::InvalidUsername,
            validation.error(),
        });
    }

    if (!drmCheck())
    {
        return Unexpected(AccountAddFailure{
            AccountAddError::DrmBlocked,
            tr("You must add a Microsoft account that owns Minecraft before "
               "you can add an offline account."),
        });
    }

    const MinecraftAccountPtr account =
        MinecraftAccount::createOffline(username);
    if (AccountTask* task = account->loginOffline())
    {
        task->start();
    }

    const int existing_row = findMatchingAccount(account);
    const MinecraftAccountPtr replaced_account =
        (existing_row >= 0) ? m_accounts[existing_row] : nullptr;
    const MinecraftAccountPtr previous_default = m_defaultAccount;

    const bool saved_autosave = m_autosave;
    m_autosave = false;
    addAccount(account);
    if (count() == 1 && m_defaultAccount != account)
    {
        setDefaultAccount(account);
    }
    m_autosave = saved_autosave;

    if (m_autosave && !saveList())
    {
        m_autosave = false;
        if (replaced_account)
        {
            addAccount(replaced_account);
        }
        else
        {
            const int idx = findMatchingAccount(account);
            if (idx >= 0)
            {
                removeAccountAt(idx);
            }
        }
        if (m_defaultAccount != previous_default)
        {
            setDefaultAccount(previous_default);
        }
        m_autosave = saved_autosave;
        m_last_save_ok = false;
        return Unexpected(AccountAddFailure{
            AccountAddError::SaveFailed,
            tr("Failed to save the account list."),
        });
    }

    return account;
}

void AccountList::removeAccount(QModelIndex index)
{
    if (index.isValid())
    {
        removeAccountAt(index.row());
    }
}

bool AccountList::removeAccountAt(int row)
{
    if (row < 0 || row >= m_accounts.size())
    {
        return false;
    }

    const auto account = m_accounts[row];
    const bool default_changed = (account == m_defaultAccount);
    if (default_changed)
    {
        m_defaultAccount = nullptr;
    }
    const bool was_active = account->isActive();
    account->disconnect(this);

    beginRemoveRows(QModelIndex(), row, row);
    m_accounts.removeAt(row);
    endRemoveRows();

    if (was_active)
    {
        Q_EMIT listActivityChanged();
        endActivity();
    }
    onListChanged();
    if (default_changed)
    {
        Q_EMIT defaultAccountChanged();
    }
    return true;
}

MinecraftAccountPtr AccountList::defaultAccount() const
{
    return m_defaultAccount;
}

void AccountList::setDefaultAccount(MinecraftAccountPtr account)
{
    if (!account && m_defaultAccount)
    {
        int row = 0;
        const auto previous_default_account = m_defaultAccount;
        m_defaultAccount = nullptr;
        for (const MinecraftAccountPtr& candidate : std::as_const(m_accounts))
        {
            if (candidate == previous_default_account)
            {
                Q_EMIT dataChanged(index(row),
                                 index(row, columnCount(QModelIndex()) - 1));
            }
            row++;
        }
        onDefaultAccountChanged();
    }
    else
    {
        const auto current_default_account = m_defaultAccount;
        int current_default_row = -1;
        auto new_default_account = m_defaultAccount;
        int new_default_row = -1;
        int row = 0;
        for (const MinecraftAccountPtr& candidate : std::as_const(m_accounts))
        {
            if (candidate == account)
            {
                new_default_account = candidate;
                new_default_row = row;
            }
            if (current_default_account == candidate)
            {
                current_default_row = row;
            }
            row++;
        }
        if (current_default_account != new_default_account)
        {
            m_defaultAccount = new_default_account;
            if (current_default_row != -1)
            {
                Q_EMIT dataChanged(index(current_default_row),
                                 index(current_default_row,
                                       columnCount(QModelIndex()) - 1));
            }
            if (new_default_row != -1)
            {
                Q_EMIT dataChanged(index(new_default_row),
                                 index(new_default_row,
                                       columnCount(QModelIndex()) - 1));
            }
            onDefaultAccountChanged();
        }
        else
        {
            m_last_save_ok = true;
        }
    }
}

bool AccountList::drmCheck() const
{
#ifdef LAUNCHER_STRICT_DRM
    return anyAccountIsValid();
#else
    return true;
#endif
}

void AccountList::accountChanged()
{
    // the list changed. there is no doubt.
    onListChanged();
}

void AccountList::accountActivityChanged(bool active)
{
    const auto* account = qobject_cast<MinecraftAccount*>(sender());
    for (int i = 0; i < count(); i++)
    {
        if (at(i).get() == account)
        {
            Q_EMIT dataChanged(index(i),
                             index(i, columnCount(QModelIndex()) - 1));
            break;
        }
    }
    Q_EMIT listActivityChanged();
    if (active)
    {
        beginActivity();
    }
    else
    {
        endActivity();
    }
}

void AccountList::onListChanged()
{
    if (m_autosave)
    {
        // TODO: Alert the user if this fails.
        saveList();
    }

    Q_EMIT listChanged();
}

void AccountList::onDefaultAccountChanged()
{
    if (m_autosave)
    {
        saveList();
    }

    Q_EMIT defaultAccountChanged();
}

int AccountList::count() const
{
    return m_accounts.count();
}

QVariant AccountList::data(const QModelIndex& index, int role) const
{
    if (!index.isValid())
    {
        return QVariant();
    }

    if (index.row() >= count())
    {
        return QVariant();
    }

    const MinecraftAccountPtr account = at(index.row());

    switch (role)
    {
        case Qt::DisplayRole:
            switch (index.column())
            {
                case ProfileNameColumn:
                {
                    return account->profileName();
                }

                case NameColumn:
                    return account->accountDisplayString();

                case TypeColumn:
                {
                    return account->typeDisplayName();
                }

                case StatusColumn:
                {
                    switch (account->accountState())
                    {
                        case AccountState::Unchecked:
                        {
                            return tr("Unchecked", "Account status");
                        }
                        case AccountState::Offline:
                        {
                            return tr("Offline", "Account status");
                        }
                        case AccountState::Online:
                        {
                            return tr("Ready", "Account status");
                        }
                        case AccountState::Working:
                        {
                            return tr("Working", "Account status");
                        }
                        case AccountState::Errored:
                        {
                            return tr("Errored", "Account status");
                        }
                        case AccountState::Expired:
                        {
                            return tr("Expired", "Account status");
                        }
                        case AccountState::Disabled:
                        {
                            return tr("Disabled", "Account status");
                        }
                        case AccountState::Gone:
                        {
                            return tr("Gone", "Account status");
                        }
                        case AccountState::Queued:
                        {
                            qCWarning(lcAuth) << "Unhandled account state Queued";
                            [[fallthrough]];
                        }
                        default:
                            return tr("Unknown", "Account status");
                    }
                }

                default:
                    return QVariant();
            }

        case Qt::ToolTipRole:
            return account->accountDisplayString();

        case PointerRole:
            return QVariant::fromValue(account);

        case Qt::CheckStateRole:
            switch (index.column())
            {
                case ProfileNameColumn:
                    return account == m_defaultAccount ? Qt::Checked
                                                       : Qt::Unchecked;
            }
            [[fallthrough]];
        default:
            return QVariant();
    }
}

QVariant AccountList::headerData(int section, Qt::Orientation /*orientation*/,
                                 int role) const
{
    switch (role)
    {
        case Qt::DisplayRole:
            switch (section)
            {
                case ProfileNameColumn:
                    return tr("Username");
                case NameColumn:
                    return tr("Account");
                case TypeColumn:
                    return tr("Type");
                case StatusColumn:
                    return tr("Status");
                default:
                    return QVariant();
            }

        case Qt::ToolTipRole:
            switch (section)
            {
                case ProfileNameColumn:
                    return tr(
                        "Minecraft username associated with the account.");
                case NameColumn:
                    return tr("User name of the account.");
                case TypeColumn:
                    return tr("Type of the account.");
                case StatusColumn:
                    return tr("Current status of the account.");
                default:
                    return QVariant();
            }

        default:
            return QVariant();
    }
}

int AccountList::rowCount(const QModelIndex&) const
{
    // Return count
    return count();
}

int AccountList::columnCount(const QModelIndex&) const
{
    return NUM_COLUMNS;
}

Qt::ItemFlags AccountList::flags(const QModelIndex& index) const
{
    if (index.row() < 0 || index.row() >= rowCount(index) || !index.isValid())
    {
        return Qt::NoItemFlags;
    }

    return Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable;
}

bool AccountList::setData(const QModelIndex& index, const QVariant& value,
                          int role)
{
    if (!index.isValid() || index.row() < 0 || index.row() >= rowCount(index))
    {
        return false;
    }

    if (role == Qt::CheckStateRole && value == Qt::Checked)
    {
        const MinecraftAccountPtr account = at(index.row());
        setDefaultAccount(account);
        return true;
    }

    return false;
}

bool AccountList::loadList()
{
    m_load_error.clear();
    m_needs_damaged_backup = false;
    if (m_listFilePath.isEmpty())
    {
        qCCritical(lcAuth) << "Can't load Mojang account list. No file path given and "
                       "no default set.";
        return false;
    }

    const QFileInfo file_info(m_listFilePath);
    if (!file_info.exists() && !file_info.isSymLink() &&
        !file_info.isJunction())
    {
        qCDebug(lcAuth) << "Account list file does not exist yet:"
                        << m_listFilePath;
        return false;
    }

    QFile file(m_listFilePath);
    if (file_info.isDir() || !file.open(QIODevice::ReadOnly))
    {
        m_load_error =
            tr("Failed to read account list file '%1'.").arg(m_listFilePath);
        m_needs_damaged_backup = true;
        qCCritical(lcAuth) << m_load_error.toUtf8();
        return false;
    }

    // Read the file and close it.
    const QByteArray json_data = file.readAll();
    file.close();

    QJsonParseError parse_error;
    const QJsonDocument json_document =
        QJsonDocument::fromJson(json_data, &parse_error);

    // Fail if the JSON is invalid.
    if (parse_error.error != QJsonParseError::NoError)
    {
        m_load_error = tr("Failed to parse account list file '%1': %2 at "
                          "offset %3.")
                           .arg(m_listFilePath, parse_error.errorString(),
                                QString::number(parse_error.offset));
        m_needs_damaged_backup = true;
        qCCritical(lcAuth) << m_load_error.toUtf8();
        return false;
    }

    // Make sure the root is an object.
    if (!json_document.isObject())
    {
        m_load_error =
            tr("Invalid account list file '%1': root should be a JSON object.")
                .arg(m_listFilePath);
        m_needs_damaged_backup = true;
        qCCritical(lcAuth) << m_load_error.toUtf8();
        return false;
    }

    const QJsonObject root = json_document.object();

    // Make sure the format version matches.
    const auto list_version =
        root.value("formatVersion"_L1).toVariant().toInt();
    switch (list_version)
    {
        case AccountListVersion::MojangMSA:
        {
            return loadV3(root);
        }
        break;
        default:
        {
            m_load_error =
                tr("Unsupported account list format version in '%1'.")
                    .arg(m_listFilePath);
            m_needs_damaged_backup = true;
            qCWarning(lcAuth)
                << "Unknown format version when loading account list"
                << m_listFilePath;
            return false;
        }
    }
}

bool AccountList::loadV3(const QJsonObject& root)
{
    m_load_error.clear();
    m_needs_damaged_backup = false;
    beginResetModel();
    if (root.contains("accounts"_L1) && !root.value("accounts"_L1).isArray())
    {
        endResetModel();
        m_load_error =
            tr("Invalid account list file '%1': 'accounts' must be an array.")
                .arg(m_listFilePath);
        m_needs_damaged_backup = true;
        qCCritical(lcAuth) << m_load_error.toUtf8();
        return false;
    }

    int failed_entries = 0;
    const QJsonArray accounts = root.value("accounts"_L1).toArray();
    for (const QJsonValue& account_value : accounts)
    {
        if (!account_value.isObject())
        {
            qCWarning(lcAuth) << "Failed to load an account.";
            ++failed_entries;
            continue;
        }
        const QJsonObject account_object = account_value.toObject();
        const MinecraftAccountPtr account =
            MinecraftAccount::loadFromJsonV3(account_object);
        if (account.get() != nullptr)
        {
            if (findMatchingAccount(account) != -1)
            {
                continue;
            }
            connect(account.get(), &MinecraftAccount::changed, this,
                    &AccountList::accountChanged);
            connect(account.get(), &MinecraftAccount::activityChanged, this,
                    &AccountList::accountActivityChanged);
            m_accounts.append(account);
            if (account_object.value("active"_L1).toBool(false))
            {
                m_defaultAccount = account;
            }
        }
        else
        {
            qCWarning(lcAuth) << "Failed to load an account.";
            ++failed_entries;
        }
    }
    endResetModel();
    if (failed_entries > 0)
    {
        m_load_error = tr("Failed to load %1 account(s) from '%2'.")
                           .arg(failed_entries)
                           .arg(m_listFilePath);
        m_needs_damaged_backup = true;
        return false;
    }
    return true;
}

bool AccountList::saveList()
{
    m_last_save_ok = false;
    if (m_read_only)
    {
        return false;
    }
    if (m_listFilePath.isEmpty())
    {
        qCCritical(lcAuth) << "Can't save Mojang account list. No file path given and "
                       "no default set.";
        return false;
    }
    // make sure the parent folder exists
    if (!FS::ensureFilePathExists(m_listFilePath))
    {
        return false;
    }

    std::optional<QString> backup_path;
    if (m_needs_damaged_backup)
    {
        backup_path = backupDamagedListFile(m_listFilePath);
        if (!backup_path)
        {
            return false;
        }
    }

    // make sure the file wasn't overwritten with a folder before (fixes a bug)
    const QFileInfo file_info(m_listFilePath);
    if (file_info.isDir())
    {
        FS::deletePath(m_listFilePath);
    }

    qCDebug(lcAuth) << "Writing account list to" << m_listFilePath;

    qCDebug(lcAuth) << "Building JSON data structure.";
    // Build the JSON document to write to the list file.
    QJsonObject root;

    root.insert(u"formatVersion"_s, AccountListVersion::MojangMSA);

    // Build a list of accounts.
    qCDebug(lcAuth) << "Building account array.";
    QJsonArray accounts;
    for (const MinecraftAccountPtr& account : std::as_const(m_accounts))
    {
        QJsonObject account_object = account->saveToJson();
        if (m_defaultAccount == account)
        {
            account_object[u"active"_s] = true;
        }
        accounts.append(account_object);
    }

    // Insert the account list into the root object.
    root.insert(u"accounts"_s, accounts);

    // Create a JSON document object to convert our JSON to bytes.
    const QJsonDocument document(root);

    // Now that we're done building the JSON object, we can write it to the
    // file.
    qCDebug(lcAuth) << "Writing account list to file.";
    const QFileDevice::Permissions permissions =
        QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser |
        QFile::WriteUser;
    if (const auto res = FS::write(m_listFilePath, document.toJson(),
                                   permissions);
        res)
    {
        qCDebug(lcAuth) << "Saved account list to" << m_listFilePath;
        m_needs_damaged_backup = false;
        m_last_save_ok = true;
        return true;
    }
    else
    {
        if (backup_path && !backup_path->isEmpty())
        {
            if (!QFile::rename(*backup_path, m_listFilePath))
            {
                qCCritical(lcAuth)
                    << "Failed to restore damaged account list from"
                    << *backup_path << "to" << m_listFilePath;
            }
        }
        qCCritical(lcAuth) << "Failed to write the account list file:"
                           << res.error();
        return false;
    }
}

void AccountList::setListFilePath(const QString& path, bool autosave)
{
    m_listFilePath = path;
    m_autosave = autosave;
}

bool AccountList::anyAccountIsValid() const
{
    for (const auto& account : std::as_const(m_accounts))
    {
        if (account->ownsMinecraft())
        {
            return true;
        }
    }
    return false;
}

void AccountList::fillQueue()
{
    if (m_defaultAccount && m_defaultAccount->shouldRefresh())
    {
        const auto id_to_refresh = m_defaultAccount->internalId();
        if (m_refreshQueue.indexOf(id_to_refresh) == -1)
        {
            m_refreshQueue.push_back(id_to_refresh);
            qCDebug(lcAuth) << "AccountList: Queued default account with internal ID "
                     << id_to_refresh << " to refresh first";
        }
    }

    for (int i = 0; i < count(); i++)
    {
        const auto account = at(i);
        if (account == m_defaultAccount)
        {
            continue;
        }

        if (account->shouldRefresh())
        {
            const auto id_to_refresh = account->internalId();
            queueRefresh(id_to_refresh);
        }
    }
    tryNext();
}

void AccountList::requestRefresh(const QString& id)
{
    const auto queue_index = m_refreshQueue.indexOf(id);
    if (queue_index != -1)
    {
        m_refreshQueue.removeAt(queue_index);
    }
    m_refreshQueue.push_front(id);
    qCDebug(lcAuth) << "AccountList: Pushed account with internal ID " << id
             << " to the front of the queue";
    if (!isActive())
    {
        tryNext();
    }
}

void AccountList::queueRefresh(const QString& id)
{
    if (m_refreshQueue.indexOf(id) != -1)
    {
        return;
    }
    m_refreshQueue.push_back(id);
    qCDebug(lcAuth) << "AccountList: Queued account with internal ID " << id
             << " to refresh";
}

void AccountList::tryNext()
{
    if (m_currentTask)
    {
        return;
    }
    if (isActive())
    {
        m_nextTimer->start(1000 * 20);
        return;
    }

    while (m_refreshQueue.length())
    {
        const auto account_id = m_refreshQueue.front();
        m_refreshQueue.pop_front();
        for (int i = 0; i < count(); i++)
        {
            const auto account = at(i);
            if (account->internalId() == account_id)
            {
                m_currentTask = account->refresh();
                if (m_currentTask)
                {
                    m_currentAccount = account;
                    connect(m_currentTask.data(), &AccountTask::succeeded, this,
                            &AccountList::authSucceeded);
                    connect(m_currentTask.data(), &AccountTask::failed, this,
                            &AccountList::authFailed);
                    connect(m_currentTask.data(), &AccountTask::aborted, this,
                            &AccountList::authAborted);
                    m_currentTask->start();
                    qCDebug(lcAuth) << "RefreshSchedule: Processing account "
                             << account->accountDisplayString()
                             << " with internal ID " << account_id;
                    return;
                }
            }
        }
        qCDebug(lcAuth) << "RefreshSchedule: Account with with internal ID "
                 << account_id << " not found.";
    }
    // if we get here, no account needed refreshing. Schedule refresh in an
    // hour.
    m_refreshTimer->start(1000 * 3600);
}

void AccountList::finishRefreshTask()
{
    if (m_currentTask)
    {
        disconnect(m_currentTask.data(), nullptr, this, nullptr);
    }
    m_currentTask.clear();
    m_currentAccount.reset();
    m_nextTimer->start(1000 * 20);
}

void AccountList::authSucceeded()
{
    qCDebug(lcAuth) << "RefreshSchedule: Background account refresh succeeded";
    finishRefreshTask();
}

void AccountList::authFailed(QString reason)
{
    qCDebug(lcAuth) << "RefreshSchedule: Background account refresh failed: "
                    << reason;
    finishRefreshTask();
}

void AccountList::authAborted()
{
    qCDebug(lcAuth) << "RefreshSchedule: Background account refresh aborted";
    finishRefreshTask();
}

bool AccountList::isActive() const
{
    return m_activityCount != 0;
}

void AccountList::beginActivity()
{
    const bool activating = (m_activityCount == 0);
    m_activityCount++;
    if (activating)
    {
        Q_EMIT activityChanged(true);
    }
}

void AccountList::endActivity()
{
    if (m_activityCount == 0)
    {
        qCWarning(lcAuth) << "AccountList: Activity count would become below zero";
        return;
    }
    const bool deactivating = (m_activityCount == 1);
    m_activityCount--;
    if (deactivating)
    {
        Q_EMIT activityChanged(false);
    }
}

#include "moc_AccountList.cpp"
