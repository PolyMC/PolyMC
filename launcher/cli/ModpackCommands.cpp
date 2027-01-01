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

#include "cli/ModpackCommands.h"

#include "Application.h"
#include "InstanceImportTask.h"
#include "InstanceList.h"
#include "InstanceStaging.h"
#include "QObjectPtr.h"
#include "Result.h"
#include "cli/InstanceLookup.h"
#include "cli/InterruptWatcher.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "modplatform/modrinth/ModrinthSource.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>
#include <QUrlQuery>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace Cli
{

namespace ModpackDetail
{

QJsonArray blockedModsToJson(const QList<ModPlatform::BlockedModInfo>& mods)
{
    QJsonArray array;
    for (const auto& mod : mods)
    {
        QJsonObject obj;
        obj.insert(u"name"_s, mod.name);
        obj.insert(u"url"_s, mod.url);
        if (!mod.target_folder.isEmpty())
        {
            obj.insert(u"targetFolder"_s, mod.target_folder);
        }
        array.append(obj);
    }
    return array;
}

QJsonArray untrustedModsToJson(const QList<ModPlatform::UntrustedModInfo>& mods)
{
    QJsonArray array;
    for (const auto& mod : mods)
    {
        QJsonObject obj;
        obj.insert(u"path"_s, mod.path);
        obj.insert(u"urls"_s, QJsonArray::fromStringList(mod.urls));
        array.append(obj);
    }
    return array;
}

ExitCode exitCodeForStagingFailure(const InstanceStaging& staging) noexcept
{
    if (staging.wasNotFoundError())
    {
        return ExitCode::NotFound;
    }
    if (staging.wasAuthError())
    {
        return ExitCode::AuthFailure;
    }
    if (staging.wasNetworkError())
    {
        return ExitCode::NetworkFailure;
    }
    return ExitCode::GeneralFailure;
}

void appendStagingResultFields(QJsonObject& obj, const InstanceStaging& staging,
                               const QStringList& warnings)
{
    if (!staging.blockedMods().isEmpty())
    {
        obj.insert(u"blockedMods"_s,
                   blockedModsToJson(staging.blockedMods()));
    }
    if (!staging.untrustedMods().isEmpty())
    {
        obj.insert(u"untrustedMods"_s,
                   untrustedModsToJson(staging.untrustedMods()));
    }
    if (!warnings.isEmpty())
    {
        obj.insert(u"warnings"_s, QJsonArray::fromStringList(warnings));
    }
}

void writeStagingNotices(Output& output, const InstanceStaging& staging,
                         const QStringList& warnings)
{
    if (!staging.blockedMods().isEmpty())
    {
        output.writeStatus(u"Skipped %1 blocked mod(s) (--allow-blocked):"_s
                               .arg(staging.blockedMods().size()));
        for (const auto& mod : staging.blockedMods())
        {
            output.writeStatus(u"  - %1: %2"_s.arg(mod.name, mod.url));
        }
    }
    if (!staging.untrustedMods().isEmpty())
    {
        output.writeStatus(
            u"Allowed %1 untrusted mod(s) (--allow-untrusted):"_s.arg(
                staging.untrustedMods().size()));
        for (const auto& mod : staging.untrustedMods())
        {
            if (mod.urls.isEmpty())
            {
                output.writeStatus(u"  - %1 (bundled)"_s.arg(mod.path));
            }
            else
            {
                output.writeStatus(
                    u"  - %1: %2"_s.arg(mod.path, mod.urls.join(u", "_s)));
            }
        }
    }
    for (const QString& warning : warnings)
    {
        output.writeStatus(u"Warning: "_s + warning);
    }
}

struct ResolvedSource
{
    QUrl m_url;
    QString m_display_source;
    QString m_default_name;
};

struct SourceError
{
    ExitCode m_code = ExitCode::UsageError;
    QString m_message;
};

Expected<ResolvedSource, SourceError> resolveLocalImportFile(
    const QString& local_path)
{
    const QFileInfo info(local_path);
    if (!info.exists())
    {
        return Unexpected(SourceError{
            ExitCode::NotFound,
            u"Modpack file not found: '%1'."_s.arg(local_path)});
    }
    if (!info.isFile())
    {
        return Unexpected(SourceError{
            ExitCode::UsageError,
            u"Modpack path is not a file: '%1'."_s.arg(local_path)});
    }
    const QString canonical = info.canonicalFilePath().isEmpty()
                                  ? info.absoluteFilePath()
                                  : info.canonicalFilePath();
    QString default_name = info.completeBaseName();
    if (default_name.isEmpty())
    {
        default_name = u"Imported Modpack"_s;
    }
    return ResolvedSource{QUrl::fromLocalFile(canonical), canonical,
                          default_name};
}

Expected<ResolvedSource, SourceError> resolveImportSource(
    const QString& raw, const QString& original_cwd)
{
    const QString trimmed = raw.trimmed();
    if (trimmed.isEmpty())
    {
        return Unexpected(
            SourceError{ExitCode::UsageError,
                        u"Modpack source path or URL must not be empty."_s});
    }

    if (trimmed.contains("://"_L1))
    {
        QString input = trimmed;
        QUrl url(input, QUrl::TolerantMode);
        const QString scheme = url.scheme().toLower();
        if (scheme == "http"_L1 || scheme == "https"_L1)
        {
            if (!url.isValid() || url.host().isEmpty())
            {
                return Unexpected(SourceError{ExitCode::UsageError,
                                              u"Invalid modpack URL."_s});
            }

            QString default_name = QFileInfo(url.fileName()).completeBaseName();
            const QString host = url.host().toLower();
            const bool is_curseforge =
                host == "curseforge.com"_L1 ||
                host.endsWith(".curseforge.com"_L1);
            if (is_curseforge && url.hasQuery())
            {
                const QUrlQuery query(url);
                const auto items = query.queryItems(QUrl::FullyDecoded);
                bool has_client_y = false;
                QList<QPair<QString, QString>> remaining;
                remaining.reserve(items.size());
                for (const auto& item : items)
                {
                    if (item.first.compare("client"_L1, Qt::CaseInsensitive) ==
                            0 &&
                        item.second.compare("y"_L1, Qt::CaseInsensitive) == 0)
                    {
                        has_client_y = true;
                    }
                    else
                    {
                        remaining.append(item);
                    }
                }
                if (has_client_y)
                {
                    QString path = url.path();
                    while (path.endsWith(u'/'))
                    {
                        path.chop(1);
                    }
                    if (default_name.isEmpty())
                    {
                        default_name = QFileInfo(path).completeBaseName();
                    }
                    if (!path.endsWith("/file"_L1, Qt::CaseInsensitive))
                    {
                        path.append(u"/file"_s);
                    }
                    url.setPath(path);
                    QUrlQuery updated_query;
                    updated_query.setQueryItems(remaining);
                    url.setQuery(updated_query);
                }
            }
            if (default_name.isEmpty())
            {
                default_name = QFileInfo(url.fileName()).completeBaseName();
            }
            if (default_name.isEmpty() ||
                default_name.compare("file"_L1, Qt::CaseInsensitive) == 0)
            {
                default_name = u"Imported Modpack"_s;
            }
            const QString sanitized_display = url.toString(
                QUrl::RemoveUserInfo | QUrl::RemoveQuery | QUrl::RemoveFragment);
            return ResolvedSource{url, sanitized_display, default_name};
        }
        if (scheme == "file"_L1)
        {
            return resolveLocalImportFile(url.toLocalFile());
        }
        return Unexpected(SourceError{
            ExitCode::UsageError,
            u"Unsupported URL scheme '%1'. Expected local path, http://, "
            "https://, or file://."_s.arg(scheme)});
    }

    const QDir base_dir(original_cwd.isEmpty() ? QDir::currentPath()
                                               : original_cwd);
    return resolveLocalImportFile(base_dir.absoluteFilePath(trimmed));
}

InstanceImportTask* createImportTaskForSource(const ResolvedSource& source)
{
    auto* import_task = new InstanceImportTask(source.m_url, nullptr, false);
    if (!source.m_url.isLocalFile())
    {
        if (const auto modrinth_src = Modrinth::findSourceByHost(source.m_url))
        {
            import_task->setModrinthSource(*modrinth_src, {});
        }
    }
    return import_task;
}

class ModpackStagingCommand : public Command
{
    Q_OBJECT

public:
    explicit ModpackStagingCommand(QObject* parent = nullptr)
        : Command(parent), m_interrupt(this)
    {
        m_interrupt.setOneShot(false);
        connect(&m_interrupt, &InterruptWatcher::interrupted, this,
                &ModpackStagingCommand::onInterrupted);
    }
    ~ModpackStagingCommand() override
    {
        m_interrupt.uninstall();
        if (m_staging)
        {
            m_staging->disconnect(this);
            m_staging->cancelAndDestroyStaging();
        }
    }

    QString group() const override
    {
        return u"modpack"_s;
    }
    bool changesData() const noexcept override
    {
        return true;
    }

protected:
    void failError(ExitCode code, const QString& message,
                   const QJsonObject& details = {})
    {
        m_interrupt.uninstall();
        if (m_context.m_output)
        {
            m_context.m_output->writeError(code, message, details);
        }
        finish(code);
    }

    virtual void abortActiveWork()
    {
        if (m_staging && m_staging->isRunning())
        {
            m_staging->abort();
        }
    }

    bool startStaging(InstanceTask* task)
    {
        ModPlatform::ModpackInstallPolicy policy;
        policy.prompt_mode = ModPlatform::PromptMode::Headless;
        policy.allow_blocked_mods =
            m_context.m_args.hasOption(u"allow-blocked"_s);
        policy.allow_untrusted_mods =
            m_context.m_args.hasOption(u"allow-untrusted"_s);
        policy.allow_missing_index =
            m_context.m_args.hasOption(u"allow-missing-index"_s);
        policy.fetch_curseforge_key =
            m_context.m_args.hasOption(u"fetch-curseforge-key"_s);
        task->setInstallPolicy(policy);

        if (m_context.m_app->holdsDataDirLock())
        {
            m_context.m_app->instances()->cleanupStaleStaging();
        }

        Task* wrapped = m_context.m_app->instances()->wrapInstanceTask(task);
        m_staging.reset(qobject_cast<InstanceStaging*>(wrapped));
        if (!m_staging)
        {
            delete wrapped;
            failError(ExitCode::GeneralFailure,
                      u"Failed to start instance staging task."_s);
            return false;
        }

        m_interrupt.install();
        connect(m_staging.get(), &Task::status, this,
                &ModpackStagingCommand::onStatus);
        connect(m_staging.get(), &Task::finished, this,
                &ModpackStagingCommand::onStagingFinished);
        m_staging->start();
        return true;
    }

    virtual QString defaultFailureMessage() const = 0;
    virtual QString displaySource() const
    {
        return {};
    }
    virtual void emitStagingSuccess(const InstanceStaging& staging,
                                    const QString& id, const QString& name,
                                    const QStringList& warnings) = 0;

protected Q_SLOTS:
    void onStatus(QString status)
    {
        if (m_context.m_output && !status.isEmpty() && status != m_last_status)
        {
            m_last_status = status;
            m_context.m_output->writeStatus(status);
        }
    }

private Q_SLOTS:
    void onInterrupted()
    {
        if (m_staging && m_staging->isCommitting())
        {
            return;
        }
        if (m_interrupted)
        {
            return;
        }
        m_interrupted = true;
        if (m_context.m_output)
        {
            m_context.m_output->writeStatus(u"Interrupted, cleaning up..."_s);
        }
        abortActiveWork();
    }

    void onStagingFinished()
    {
        m_interrupt.uninstall();
        auto staging = std::move(m_staging);
        if (!staging || !m_context.m_output)
        {
            failError(ExitCode::GeneralFailure, defaultFailureMessage());
            return;
        }

        if (!staging->wasSuccessful())
        {
            if (m_interrupted ||
                staging->getState() == Task::State::AbortedByUser)
            {
                failError(ExitCode::GeneralFailure, u"Interrupted."_s);
                return;
            }
            if (staging->actionRequired().active())
            {
                const auto& action = staging->actionRequired();
                const QString legacy_source =
                    m_context.m_args.m_from_legacy_flag ? displaySource()
                                                        : QString();
                failError(
                    ExitCode::UserActionNeeded,
                    formatActionRequiredMessage(action, legacy_source),
                    actionRequiredToJson(action));
                return;
            }
            const ExitCode code = exitCodeForStagingFailure(*staging);
            const QString reason = !staging->failReason().isEmpty()
                                       ? staging->failReason()
                                       : defaultFailureMessage();
            failError(code, reason);
            return;
        }

        const QString id = staging->committedInstanceId();
        const InstancePtr inst =
            m_context.m_app->instances()->getInstanceById(id);
        const QString final_name = inst ? inst->name() : id;
        const QStringList warnings = staging->warnings();
        emitStagingSuccess(*staging, id, final_name, warnings);
        finish(ExitCode::Success);
    }

protected:
    Context m_context;
    QString m_last_status;
    InterruptWatcher m_interrupt;
    bool m_interrupted = false;
    unique_qobject_ptr<InstanceStaging> m_staging;
};

class ModpackImportCommand : public ModpackStagingCommand
{
    Q_OBJECT

public:
    explicit ModpackImportCommand(QObject* parent = nullptr)
        : ModpackStagingCommand(parent)
    {
    }

    QString action() const override
    {
        return u"import"_s;
    }
    QString summary() const override
    {
        return u"Import a modpack from a local file or URL"_s;
    }
    QString description() const override
    {
        return u"Import a MultiMC, Modrinth (.mrpack), CurseForge, or Technic "
               "modpack archive from a local path or HTTP(S) URL without "
               "opening the GUI."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"source"_s, u"Local modpack archive path or HTTP(S) URL"_s, true,
             false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"name"_s, u'n', u"name"_s, u"Override the new instance name"_s,
             false},
            {u"group"_s, u'g', u"group"_s,
             u"Assign the new instance to a group"_s, false},
            {u"allow-blocked"_s, QChar(), QString(),
             u"Continue even if mods are blocked from third-party downloads"_s,
             false},
            {u"allow-untrusted"_s, QChar(), QString(),
             u"Continue even if the pack contains bundled or external mods"_s,
             false},
            {u"fetch-curseforge-key"_s, QChar(), QString(),
             u"Fetch and save the Official CurseForge Launcher API key if none "
             "is configured"_s,
             false},
        };
    }

    using Command::supportsForwarding;

    bool supportsForwarding(const ParsedCommandArgs& args) const noexcept override
    {
        return args.m_from_legacy_flag;
    }

    std::optional<ApplicationMessage> buildForwardMessage(
        const Context& context) const override
    {
        if (!context.m_args.m_from_legacy_flag)
        {
            return std::nullopt;
        }

        const auto source_res = resolveImportSource(
            context.m_args.m_positional.value(0), context.m_original_cwd);
        if (!source_res)
        {
            if (context.m_output)
            {
                context.m_output->writeError(source_res.error().m_code,
                                             source_res.error().m_message);
            }
            return std::nullopt;
        }

        ApplicationMessage msg;
        msg.command = u"import"_s;
        msg.args.insert(u"path"_s, source_res.value().m_url.toString());
        return msg;
    }

    void start(const Context& context) override
    {
        m_context = context;
        if (!m_context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return;
        }

        const auto source_res = resolveImportSource(
            m_context.m_args.m_positional.value(0), m_context.m_original_cwd);
        if (!source_res)
        {
            failError(source_res.error().m_code, source_res.error().m_message);
            return;
        }

        const QString explicit_name =
            m_context.m_args.optionValue(u"name"_s).trimmed();
        if (m_context.m_args.hasOption(u"name"_s) && explicit_name.isEmpty())
        {
            failError(ExitCode::UsageError,
                      u"Option '--name' must not be empty."_s);
            return;
        }

        if (!m_context.m_app || !m_context.m_app->instances())
        {
            failError(ExitCode::GeneralFailure,
                      u"Launcher instance manager is unavailable."_s);
            return;
        }

        m_display_source = source_res.value().m_display_source;
        m_group_name = m_context.m_args.optionValue(u"group"_s);

        auto* import_task = createImportTaskForSource(source_res.value());
        import_task->setName(!explicit_name.isEmpty()
                                 ? explicit_name
                                 : source_res.value().m_default_name);
        import_task->setIcon(u"default"_s);
        import_task->setGroup(m_group_name);
        startStaging(import_task);
    }

protected:
    QString defaultFailureMessage() const override
    {
        return u"Failed to import modpack."_s;
    }

    QString displaySource() const override
    {
        return m_display_source;
    }

    void emitStagingSuccess(const InstanceStaging& staging, const QString& id,
                            const QString& final_name,
                            const QStringList& warnings) override
    {
        const QString final_group =
            !id.isEmpty() ? m_context.m_app->instances()->getInstanceGroup(id)
                          : m_group_name;
        if (m_context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"id"_s, id);
            obj.insert(u"name"_s, final_name);
            obj.insert(u"group"_s, final_group);
            obj.insert(u"source"_s, m_display_source);
            appendStagingResultFields(obj, staging, warnings);
            m_context.m_output->writeJson(obj);
        }
        else
        {
            m_context.m_output->writeLine(
                u"Imported instance '%1' (id: %2)."_s.arg(final_name, id));
            writeStagingNotices(*m_context.m_output, staging, warnings);
        }
    }

private:
    QString m_display_source;
    QString m_group_name;
};

class ModpackUpdateCommand : public ModpackStagingCommand
{
    Q_OBJECT

public:
    explicit ModpackUpdateCommand(QObject* parent = nullptr)
        : ModpackStagingCommand(parent)
    {
    }

    QString action() const override
    {
        return u"update"_s;
    }
    QString summary() const override
    {
        return u"Update an existing instance from a modpack file or URL"_s;
    }
    QString description() const override
    {
        return u"Update an existing instance in place from a local modpack "
               "archive or HTTP(S) URL. Overwrites pack overrides and removes "
               "old pack files; requires --yes."_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Target instance ID or unique name"_s, true,
             false},
            {u"source"_s, u"Local modpack archive path or HTTP(S) URL"_s, true,
             false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"yes"_s, u'y', QString(),
             u"Confirm updating the existing instance in place"_s, false},
            {u"allow-blocked"_s, QChar(), QString(),
             u"Continue even if mods are blocked from third-party downloads"_s,
             false},
            {u"allow-untrusted"_s, QChar(), QString(),
             u"Continue even if the pack contains bundled or external mods"_s,
             false},
            {u"allow-missing-index"_s, QChar(), QString(),
             u"Continue updating even if no prior pack index file is found"_s,
             false},
            {u"fetch-curseforge-key"_s, QChar(), QString(),
             u"Fetch and save the Official CurseForge Launcher API key if none "
             "is configured"_s,
             false},
        };
    }

    void start(const Context& context) override
    {
        m_context = context;
        if (!m_context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return;
        }

        const QString raw_instance = m_context.m_args.m_positional.value(0);
        const auto source_res = resolveImportSource(
            m_context.m_args.m_positional.value(1), m_context.m_original_cwd);
        if (!source_res)
        {
            failError(source_res.error().m_code, source_res.error().m_message);
            return;
        }

        if (!m_context.m_args.hasOption(u"yes"_s))
        {
            QJsonObject details;
            details.insert(u"kind"_s, u"confirmation-required"_s);
            details.insert(u"instance"_s, raw_instance);
            failError(
                ExitCode::UserActionNeeded,
                u"Updating instance '%1' in place overwrites pack overrides "
                "and removes old pack files. Back up your worlds and pass "
                "--yes to continue."_s.arg(raw_instance),
                details);
            return;
        }

        if (!m_context.m_app || !m_context.m_app->instances())
        {
            failError(ExitCode::GeneralFailure,
                      u"Launcher instance manager is unavailable."_s);
            return;
        }

        const auto inst_res =
            resolveInstance(m_context.m_app->instances(), raw_instance);
        if (!inst_res)
        {
            QJsonObject details;
            if (!inst_res.error().m_matching_ids.isEmpty())
            {
                details.insert(u"matchingIds"_s,
                               QJsonArray::fromStringList(
                                   inst_res.error().m_matching_ids));
            }
            failError(inst_res.error().m_code, inst_res.error().m_message,
                      details);
            return;
        }

        const InstancePtr target = inst_res.value();
        if (!target->isValid())
        {
            failError(ExitCode::GeneralFailure,
                      u"Cannot update invalid instance '%1'."_s.arg(
                          target->id()));
            return;
        }
        if (target->isRunning())
        {
            failError(ExitCode::GeneralFailure,
                      u"Cannot update instance '%1' while it is running."_s.arg(
                          target->id()));
            return;
        }

        m_display_source = source_res.value().m_display_source;

        auto* import_task = createImportTaskForSource(source_res.value());
        import_task->setName(target->name());
        import_task->setIcon(target->iconKey());
        import_task->setGroup(
            m_context.m_app->instances()->getInstanceGroup(target->id()));
        import_task->setTargetInstanceId(target->id());
        startStaging(import_task);
    }

protected:
    QString defaultFailureMessage() const override
    {
        return u"Failed to update instance."_s;
    }

    void emitStagingSuccess(const InstanceStaging& staging, const QString& id,
                            const QString& final_name,
                            const QStringList& warnings) override
    {
        if (m_context.m_output->isJson())
        {
            QJsonObject obj;
            obj.insert(u"id"_s, id);
            obj.insert(u"name"_s, final_name);
            obj.insert(u"updated"_s, true);
            obj.insert(u"source"_s, m_display_source);
            appendStagingResultFields(obj, staging, warnings);
            m_context.m_output->writeJson(obj);
        }
        else
        {
            m_context.m_output->writeLine(
                u"Updated instance '%1' (id: %2)."_s.arg(final_name, id));
            writeStagingNotices(*m_context.m_output, staging, warnings);
        }
    }

private:
    QString m_display_source;
};

}  // namespace ModpackDetail

QString actionRequiredKindName(ModPlatform::ActionRequiredKind kind)
{
    switch (kind)
    {
        case ModPlatform::ActionRequiredKind::None:
            return u"none"_s;
        case ModPlatform::ActionRequiredKind::BlockedMods:
            return u"blocked-mods"_s;
        case ModPlatform::ActionRequiredKind::UntrustedMods:
            return u"untrusted-mods"_s;
        case ModPlatform::ActionRequiredKind::MissingIndexFile:
            return u"missing-index-file"_s;
        case ModPlatform::ActionRequiredKind::DangerousOverride:
            return u"dangerous-override"_s;
        case ModPlatform::ActionRequiredKind::LoaderVersionRequired:
            return u"loader-version-required"_s;
        case ModPlatform::ActionRequiredKind::CurseForgeKeyRequired:
            return u"curseforge-key-required"_s;
    }
    return u"unknown"_s;
}

QJsonObject actionRequiredToJson(
    const ModPlatform::ModpackActionRequired& action)
{
    QJsonObject obj;
    obj.insert(u"kind"_s, actionRequiredKindName(action.kind));
    if (!action.blocked_mods.isEmpty())
    {
        obj.insert(u"blockedMods"_s,
                   ModpackDetail::blockedModsToJson(action.blocked_mods));
    }
    if (!action.untrusted_mods.isEmpty())
    {
        obj.insert(u"untrustedMods"_s,
                   ModpackDetail::untrustedModsToJson(action.untrusted_mods));
    }
    if (!action.available_loader_versions.isEmpty())
    {
        obj.insert(
            u"availableLoaderVersions"_s,
            QJsonArray::fromStringList(action.available_loader_versions));
    }
    return obj;
}

QString formatActionRequiredMessage(
    const ModPlatform::ModpackActionRequired& action,
    const QString& legacy_import_source)
{
    QStringList lines;
    if (!action.message.isEmpty())
    {
        lines.append(action.message);
    }

    QString quoted_source = legacy_import_source;
    if (!quoted_source.isEmpty())
    {
        bool needs_quotes = false;
        for (const QChar ch : quoted_source)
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
    }

    switch (action.kind)
    {
        case ModPlatform::ActionRequiredKind::BlockedMods:
            for (const auto& mod : action.blocked_mods)
            {
                const QString suffix =
                    !mod.target_folder.isEmpty()
                        ? u" [%1]"_s.arg(mod.target_folder)
                        : QString();
                lines.append(
                    u"  - %1%2: %3"_s.arg(mod.name, suffix, mod.url));
            }
            if (!quoted_source.isEmpty())
            {
                lines.append(
                    u"Download these files manually, or run "
                    "'polymc modpack import %1 --allow-blocked' to skip them."_s
                        .arg(quoted_source));
            }
            else
            {
                lines.append(
                    u"Download these files manually, or re-run with "
                    "--allow-blocked to skip them."_s);
            }
            break;
        case ModPlatform::ActionRequiredKind::UntrustedMods:
            for (const auto& mod : action.untrusted_mods)
            {
                if (mod.urls.isEmpty())
                {
                    lines.append(u"  - %1 (bundled)"_s.arg(mod.path));
                }
                else
                {
                    lines.append(u"  - %1: %2"_s.arg(
                        mod.path, mod.urls.join(u", "_s)));
                }
            }
            if (!quoted_source.isEmpty())
            {
                lines.append(
                    u"Run 'polymc modpack import %1 --allow-untrusted' if you "
                    "trust this modpack."_s.arg(quoted_source));
            }
            else
            {
                lines.append(
                    u"Re-run with --allow-untrusted if you trust this modpack."_s);
            }
            break;
        case ModPlatform::ActionRequiredKind::MissingIndexFile:
            lines.append(
                u"Re-run with --allow-missing-index to update anyway."_s);
            break;
        case ModPlatform::ActionRequiredKind::LoaderVersionRequired:
            if (!action.available_loader_versions.isEmpty())
            {
                lines.append(u"Available versions: "_s +
                             action.available_loader_versions.join(u", "_s));
            }
            break;
        case ModPlatform::ActionRequiredKind::CurseForgeKeyRequired:
            if (!quoted_source.isEmpty())
            {
                lines.append(
                    u"Run 'polymc modpack import %1 --fetch-curseforge-key' to "
                    "fetch and save the key, or configure your own API key in "
                    "settings."_s.arg(quoted_source));
            }
            else
            {
                lines.append(
                    u"Re-run with --fetch-curseforge-key to fetch and save the "
                    "key, or configure your own API key in settings."_s);
            }
            break;
        case ModPlatform::ActionRequiredKind::DangerousOverride:
        case ModPlatform::ActionRequiredKind::None:
            break;
    }

    return lines.join(u'\n');
}

void registerModpackCommands(Registry& registry)
{
    registry.addGroup(u"modpack"_s, u"Import and update modpacks"_s);
    registry.add(std::make_unique<ModpackDetail::ModpackImportCommand>());
    registry.add(std::make_unique<ModpackDetail::ModpackUpdateCommand>());
}

}  // namespace Cli

#include "ModpackCommands.moc"
