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

#include "cli/InstanceCommands.h"

#include "Application.h"
#include "DesktopShortcut.h"
#include "FileSystem.h"
#include "InstanceCopyTask.h"
#include "InstanceList.h"
#include "InstanceOperations.h"
#include "InstanceStaging.h"
#include "QObjectPtr.h"
#include "cli/Command.h"
#include "cli/InstanceLookup.h"
#include "cli/InterruptWatcher.h"
#include "cli/Output.h"
#include "cli/Registry.h"
#include "icons/IconList.h"
#include "meta/Index.h"
#include "meta/VersionList.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/VanillaInstanceCreationTask.h"
#include "net/Mode.h"
#include "tasks/Task.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLatin1StringView>
#include <QPointer>
#include <QStringConverter>
#include <QStringDecoder>

#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace Cli
{
namespace InstanceCommandsDetail
{

QString resolveUserPath(const QString& path, const QString& original_cwd)
{
    if (path.isEmpty() || original_cwd.isEmpty() ||
        QFileInfo(path).isAbsolute())
    {
        return path;
    }
    return QDir(original_cwd).absoluteFilePath(path);
}

QString formatLoadersPlain(
    const QList<InstanceOperations::LoaderSummary>& loaders)
{
    if (loaders.isEmpty())
    {
        return u"-"_s;
    }
    QStringList parts;
    parts.reserve(loaders.size());
    for (const auto& loader : loaders)
    {
        parts.append(loader.version.isEmpty()
                         ? loader.name
                         : u"%1 %2"_s.arg(loader.name, loader.version));
    }
    return parts.join(u", "_s);
}

QJsonObject summaryToJson(const InstanceOperations::InstanceSummary& summary)
{
    QJsonArray loaders;
    for (const auto& loader : summary.loaders)
    {
        loaders.append(QJsonObject{{u"name"_s, loader.name},
                                   {u"uid"_s, loader.uid},
                                   {u"version"_s, loader.version}});
    }
    return {{u"id"_s, summary.id},
            {u"name"_s, summary.name},
            {u"minecraftVersion"_s, summary.minecraft_version},
            {u"loaders"_s, loaders},
            {u"group"_s, summary.group},
            {u"icon"_s, summary.icon},
            {u"notes"_s, summary.notes},
            {u"path"_s, summary.path},
            {u"valid"_s, summary.valid}};
}

QJsonObject componentToJson(const InstanceOperations::ComponentSummary& comp)
{
    return {{u"uid"_s, comp.uid},
            {u"name"_s, comp.name},
            {u"version"_s, comp.version},
            {u"enabled"_s, comp.enabled},
            {u"important"_s, comp.important},
            {u"dependencyOnly"_s, comp.dependency_only},
            {u"custom"_s, comp.custom},
            {u"removable"_s, comp.removable}};
}

QString settingTypeName(InstanceOperations::SettingType type)
{
    switch (type)
    {
        case InstanceOperations::SettingType::Path:
            return u"path"_s;
        case InstanceOperations::SettingType::IntMiB:
            return u"int-mib"_s;
        case InstanceOperations::SettingType::String:
            return u"string"_s;
    }
    return u"string"_s;
}

QJsonValue settingVariantToJson(InstanceOperations::SettingType type,
                                const QVariant& value)
{
    return (type == InstanceOperations::SettingType::IntMiB)
               ? QJsonValue(value.toInt())
               : QJsonValue(value.toString());
}

QString settingVariantToPlain(InstanceOperations::SettingType type,
                              const QVariant& value)
{
    return (type == InstanceOperations::SettingType::IntMiB)
               ? QString::number(value.toInt())
               : value.toString();
}

QJsonObject settingToJson(const InstanceOperations::InstanceSettingValue& val)
{
    return {{u"key"_s, val.cli_key},
            {u"type"_s, settingTypeName(val.type)},
            {u"value"_s, settingVariantToJson(val.type, val.value)},
            {u"default"_s, settingVariantToJson(val.type, val.default_value)},
            {u"overridden"_s, val.overridden}};
}

QJsonArray settingsToJsonArray(
    const QList<InstanceOperations::InstanceSettingValue>& values)
{
    QJsonArray arr;
    for (const auto& entry : values)
    {
        arr.append(settingToJson(entry));
    }
    return arr;
}

ExitCode mapOperationError(InstanceOperations::ErrorKind kind) noexcept
{
    switch (kind)
    {
        case InstanceOperations::ErrorKind::InvalidInput:
            return ExitCode::UsageError;
        case InstanceOperations::ErrorKind::NotFound:
            return ExitCode::NotFound;
        case InstanceOperations::ErrorKind::AlreadyExists:
        case InstanceOperations::ErrorKind::NotRemovable:
        case InstanceOperations::ErrorKind::InvalidInstance:
        case InstanceOperations::ErrorKind::Failed:
            return ExitCode::GeneralFailure;
    }
    return ExitCode::GeneralFailure;
}

QString formatTableRow(const QList<qsizetype>& widths, const QStringList& cells)
{
    QString line;
    for (qsizetype col = 0; col < widths.size() && col < cells.size(); ++col)
    {
        const QString& cell = cells.at(col);
        line += cell;
        if (col + 1 < widths.size())
        {
            line += QString(widths.at(col) - cell.size() + 2, u' ');
        }
    }
    return line;
}

void writeAlignedTable(Output& output, const QStringList& headers,
                       const QList<QStringList>& rows)
{
    QList<qsizetype> widths(headers.size(), 0);
    for (qsizetype col = 0; col < headers.size(); ++col)
    {
        widths[col] = headers.at(col).size();
    }
    for (const QStringList& row : rows)
    {
        for (qsizetype col = 0; col < headers.size() && col < row.size(); ++col)
        {
            widths[col] = qMax(widths.at(col), row.at(col).size());
        }
    }
    output.writeLine(formatTableRow(widths, headers));
    for (const QStringList& row : rows)
    {
        output.writeLine(formatTableRow(widths, row));
    }
}

class MetaVersionListLoader : public QObject
{
    Q_OBJECT

public:
    explicit MetaVersionListLoader(QObject* parent = nullptr) : QObject(parent)
    {
    }

    ~MetaVersionListLoader() override
    {
        reset();
    }

    void reset()
    {
        detachTask();
        m_list.reset();
    }

    void abort()
    {
        if (m_task)
        {
            Task* task = m_task.data();
            detachTask();
            if (task->isRunning() && task->canAbort())
            {
                task->abort();
            }
        }
        m_list.reset();
    }

    void load(Meta::VersionListPtr list, Net::Mode mode)
    {
        reset();
        m_list = std::move(list);
        if (!m_list)
        {
            Q_EMIT completed(true, false, u"Metadata list is unavailable."_s);
            return;
        }
        if (mode == Net::Mode::Offline && !m_list->versions().isEmpty())
        {
            Q_EMIT completed(false, false, {});
            return;
        }

        m_list->load(mode);
        if (mode == Net::Mode::Offline)
        {
            Q_EMIT completed(false, false, {});
            return;
        }

        Task* task = m_list->getCurrentTask();
        if (!task)
        {
            if (m_list->lastUpdateAborted())
            {
                Q_EMIT completed(false, true, m_list->lastUpdateError());
            }
            else if (m_list->lastUpdateFailed())
            {
                Q_EMIT completed(true, false, m_list->lastUpdateError());
            }
            else
            {
                Q_EMIT completed(false, false, {});
            }
            return;
        }

        m_task = task;
        connect(task, &Task::succeeded, this,
                &MetaVersionListLoader::onSucceeded, Qt::UniqueConnection);
        connect(task, &Task::failed, this, &MetaVersionListLoader::onFailed,
                Qt::UniqueConnection);
        connect(task, &Task::aborted, this, &MetaVersionListLoader::onAborted,
                Qt::UniqueConnection);
        if (!task->isRunning())
        {
            task->start();
        }
    }

    [[nodiscard]] const Meta::VersionListPtr& list() const noexcept
    {
        return m_list;
    }

Q_SIGNALS:
    void completed(bool network_failed, bool aborted, QString error_message);

private Q_SLOTS:
    void onSucceeded()
    {
        detachTask();
        Q_EMIT completed(false, false, {});
    }

    void onFailed(QString reason)
    {
        detachTask();
        Q_EMIT completed(true, false, std::move(reason));
    }

    void onAborted()
    {
        detachTask();
        Q_EMIT completed(false, true, u"Metadata download aborted."_s);
    }

private:
    void detachTask()
    {
        if (m_task)
        {
            disconnect(m_task, nullptr, this, nullptr);
            m_task.clear();
        }
    }

    Meta::VersionListPtr m_list;
    QPointer<Task> m_task;
};

class InstanceCommandBase : public Command
{
    Q_OBJECT

public:
    explicit InstanceCommandBase(const InstanceCommandDeps* deps,
                                 QObject* parent = nullptr)
        : Command(parent), m_deps(deps)
    {
    }

    QString group() const override
    {
        return u"instance"_s;
    }

    [[nodiscard]] InstanceList* instances(const Context& context) const
    {
        return (m_deps && m_deps->m_instances)
                   ? m_deps->m_instances
                   : (context.m_app ? context.m_app->instances() : nullptr);
    }

    [[nodiscard]] IconList* icons(const Context& context) const
    {
        return (m_deps && m_deps->m_icons)
                   ? m_deps->m_icons
                   : (context.m_app ? context.m_app->icons() : nullptr);
    }

    [[nodiscard]] Meta::Index* metaIndex(const Context& context) const
    {
        return (m_deps && m_deps->m_meta_index)
                   ? m_deps->m_meta_index
                   : (context.m_app ? context.m_app->metadataIndex() : nullptr);
    }

    [[nodiscard]] QString executablePath(const Context& context) const
    {
        return (m_deps && !m_deps->m_executable_path.isEmpty())
                   ? m_deps->m_executable_path
                   : (context.m_app ? context.m_app->applicationFilePath()
                                    : QString());
    }

    [[nodiscard]] QString customDataDir(const Context& context) const
    {
        return (m_deps && !m_deps->m_custom_data_dir.isEmpty())
                   ? m_deps->m_custom_data_dir
                   : (context.m_app ? context.m_app->customDataDir()
                                    : QString());
    }

    [[nodiscard]] bool isFlatpak(const Context& context) const
    {
        return m_deps ? m_deps->m_is_flatpak
                      : (context.m_app && context.m_app->isFlatpak());
    }

    using Command::finish;

    void finishOutput(Output* output, const QJsonObject& json,
                      const QString& plain_line)
    {
        if (output->isJson())
        {
            output->writeJson(json);
        }
        else
        {
            output->writeLine(plain_line);
        }
        finish(ExitCode::Success);
    }

    void failWith(Output* output, ExitCode code, const QString& message,
                  const QJsonObject& details = {})
    {
        if (output)
        {
            output->writeError(code, message, details);
        }
        finish(code);
    }

    void failWith(Output* output,
                  const InstanceOperations::OperationError& error)
    {
        failWith(output, mapOperationError(error.kind), error.message);
    }

    InstanceList* requireInstances(const Context& context)
    {
        if (!context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return nullptr;
        }
        auto* list = instances(context);
        if (!list)
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Instance list is unavailable."_s);
        }
        return list;
    }

    InstancePtr requireInstance(const Context& context,
                                InstanceList** out_list = nullptr)
    {
        if (!context.m_output)
        {
            finish(ExitCode::GeneralFailure);
            return nullptr;
        }
        auto* list = instances(context);
        const auto lookup =
            Cli::resolveInstance(list, context.m_args.m_positional.first());
        if (lookup)
        {
            if (out_list)
            {
                *out_list = list;
            }
            return lookup.value();
        }
        QJsonObject details;
        if (!lookup.error().m_matching_ids.isEmpty())
        {
            details.insert(
                u"matchingIds"_s,
                QJsonArray::fromStringList(lookup.error().m_matching_ids));
        }
        failWith(context.m_output, lookup.error().m_code,
                 lookup.error().m_message, details);
        return nullptr;
    }

    bool requireValidIcon(const Context& context, const QString& key)
    {
        auto* icon_list = icons(context);
        if (!icon_list)
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Icon list is unavailable."_s);
            return false;
        }
        if (const auto res = InstanceOperations::validateIconKey(*icon_list, key);
            !res)
        {
            failWith(context.m_output, res.error());
            return false;
        }
        return true;
    }

    void failMissingMetaList(Output* output, const QString& label,
                             bool network_failed, const QString& error_message)
    {
        if (network_failed)
        {
            failWith(output, ExitCode::NetworkFailure,
                     u"Failed to download %1 version list: %2"_s.arg(
                         label, error_message));
        }
        else
        {
            failWith(output, ExitCode::NotFound,
                     u"%1 version list is not available in local cache."_s.arg(
                         label));
        }
    }

    void failVersionSelection(Output* output, const Meta::VersionList& list,
                              const QString& requested_version,
                              const QString& selection_error,
                              bool network_failed,
                              const QString& network_error)
    {
        ExitCode code = ExitCode::NotFound;
        if (network_failed)
        {
            code = ExitCode::NetworkFailure;
        }
        else if (!requested_version.isEmpty() &&
                 list.hasVersion(requested_version))
        {
            code = ExitCode::UsageError;
        }
        failWith(output, code,
                 network_failed
                     ? u"%1 (remote metadata update failed: %2)"_s.arg(
                           selection_error, network_error)
                     : selection_error);
    }

    void finishStagedInstance(const Context& context, Task* staging_task,
                              const QString& source_id = {})
    {
        if (!staging_task || !staging_task->wasSuccessful())
        {
            const QString reason = staging_task ? staging_task->failReason()
                                                : u"Instance task failed."_s;
            failWith(context.m_output, ExitCode::GeneralFailure, reason);
            return;
        }
        const auto* staging = qobject_cast<InstanceStaging*>(staging_task);
        const QString committed_id =
            staging ? staging->committedInstanceId() : QString();
        auto* list = instances(context);
        const auto inst = list ? list->getInstanceById(committed_id) : nullptr;
        if (!inst)
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Instance was committed but could not be reloaded."_s);
            return;
        }

        const auto summary = InstanceOperations::summarizeInstance(*list, *inst);
        QJsonObject obj = summaryToJson(summary);
        if (!source_id.isEmpty())
        {
            obj.insert(u"sourceId"_s, source_id);
        }
        finishOutput(
            context.m_output, obj,
            source_id.isEmpty()
                ? u"Created instance '%1' (%2)."_s.arg(summary.id, summary.name)
                : u"Copied instance '%1' to '%2' (%3)."_s.arg(
                      source_id, summary.id, summary.name));
    }

protected:
    const InstanceCommandDeps* m_deps = nullptr;
};

using SyncHandler = void (*)(InstanceCommandBase&, const Context&);

struct SyncActionSpec
{
    QLatin1StringView action;
    QLatin1StringView summary;
    bool changes_data = false;
    QList<ArgSpec> arguments;
    QList<OptionSpec> options;
    SyncHandler handler = nullptr;
    QString description;
};

class SyncInstanceCommand : public InstanceCommandBase
{
    Q_OBJECT

public:
    SyncInstanceCommand(SyncActionSpec spec, const InstanceCommandDeps* deps,
                        QObject* parent = nullptr)
        : InstanceCommandBase(deps, parent), m_spec(std::move(spec))
    {
    }

    QString action() const override
    {
        return QString::fromLatin1(m_spec.action);
    }

    QString summary() const override
    {
        return QString::fromLatin1(m_spec.summary);
    }

    QString description() const override
    {
        return m_spec.description;
    }

    QList<ArgSpec> arguments() const override
    {
        return m_spec.arguments;
    }

    QList<OptionSpec> options() const override
    {
        return m_spec.options;
    }

    bool changesData() const noexcept override
    {
        return m_spec.changes_data;
    }

    void start(const Context& context) override
    {
        m_spec.handler(*this, context);
    }

private:
    SyncActionSpec m_spec;
};

void handleList(InstanceCommandBase& cmd, const Context& context)
{
    auto* list = cmd.requireInstances(context);
    if (!list)
    {
        return;
    }

    const bool filter_group = context.m_args.hasOption(u"group"_s);
    const QString group_filter = context.m_args.optionValue(u"group"_s);

    const auto all = InstanceOperations::listInstances(*list);
    QList<InstanceOperations::InstanceSummary> summaries;
    summaries.reserve(all.size());
    for (const auto& entry : all)
    {
        if (!filter_group || entry.group == group_filter)
        {
            summaries.append(entry);
        }
    }

    if (context.m_output->isJson())
    {
        QJsonArray items;
        for (const auto& entry : summaries)
        {
            items.append(summaryToJson(entry));
        }
        context.m_output->writeJson(items);
    }
    else if (!summaries.isEmpty())
    {
        QList<QStringList> rows;
        rows.reserve(summaries.size());
        for (const auto& entry : summaries)
        {
            rows.append({
                entry.id,
                entry.name,
                entry.minecraft_version.isEmpty() ? u"-"_s
                                                  : entry.minecraft_version,
                formatLoadersPlain(entry.loaders),
                entry.group.isEmpty() ? u"-"_s : entry.group,
            });
        }
        writeAlignedTable(
            *context.m_output,
            {u"ID"_s, u"NAME"_s, u"MINECRAFT"_s, u"LOADER"_s, u"GROUP"_s},
            rows);
    }
    cmd.finish(ExitCode::Success);
}

void handleRename(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    const QString old_name = inst->name();
    const auto res = InstanceOperations::renameInstance(
        *inst, context.m_args.m_positional.at(1));
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output,
        {{u"id"_s, inst->id()},
         {u"oldName"_s, old_name},
         {u"name"_s, res.value()}},
        u"Renamed instance '%1' to '%2'."_s.arg(inst->id(), res.value()));
}

void handleGroup(InstanceCommandBase& cmd, const Context& context)
{
    const bool clear = context.m_args.hasOption(u"clear"_s);
    const bool has_group = context.m_args.m_positional.size() >= 2;
    if (clear == has_group)
    {
        cmd.failWith(context.m_output, ExitCode::UsageError,
                     u"Specify either '<group>' or '--clear', not both."_s);
        return;
    }

    InstanceList* list = nullptr;
    const auto inst = cmd.requireInstance(context, &list);
    if (!inst)
    {
        return;
    }

    const QString target =
        clear ? QString() : context.m_args.m_positional.at(1);
    const auto res =
        InstanceOperations::setInstanceGroup(*list, inst->id(), target);
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output, {{u"id"_s, inst->id()}, {u"group"_s, res.value()}},
        res.value().isEmpty()
            ? u"Cleared group for instance '%1'."_s.arg(inst->id())
            : u"Set group for instance '%1' to '%2'."_s.arg(inst->id(),
                                                            res.value()));
}

void handleIcon(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }
    auto* icon_list = cmd.icons(context);
    if (!icon_list)
    {
        cmd.failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Icon list is unavailable."_s);
        return;
    }

    const auto res = InstanceOperations::setInstanceIcon(
        *inst, *icon_list, context.m_args.m_positional.at(1));
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output, {{u"id"_s, inst->id()}, {u"icon"_s, res.value()}},
        u"Set icon for instance '%1' to '%2'."_s.arg(inst->id(), res.value()));
}

void handleNotes(InstanceCommandBase& cmd, const Context& context)
{
    const bool has_text = context.m_args.m_positional.size() >= 2;
    const bool has_file = context.m_args.hasOption(u"file"_s);
    const bool clear = context.m_args.hasOption(u"clear"_s);
    if (static_cast<int>(has_text) + static_cast<int>(has_file) +
            static_cast<int>(clear) !=
        1)
    {
        cmd.failWith(context.m_output, ExitCode::UsageError,
                     u"Specify exactly one of '<text>', '--file <path>', or "
                     "'--clear'."_s);
        return;
    }

    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    QString text;
    if (has_text)
    {
        text = context.m_args.m_positional.at(1);
    }
    else if (has_file)
    {
        const QString raw_path = context.m_args.optionValue(u"file"_s);
        if (raw_path.trimmed().isEmpty())
        {
            cmd.failWith(context.m_output, ExitCode::UsageError,
                         u"Notes file path must not be empty."_s);
            return;
        }
        const QString file_path =
            resolveUserPath(raw_path, context.m_original_cwd);
        const QFileInfo info(file_path);
        if (!info.exists())
        {
            cmd.failWith(context.m_output, ExitCode::NotFound,
                         u"Notes file '%1' not found."_s.arg(raw_path));
            return;
        }
        if (!info.isFile())
        {
            cmd.failWith(context.m_output, ExitCode::UsageError,
                         u"Notes path '%1' is not a regular file."_s.arg(
                             raw_path));
            return;
        }
        constexpr qint64 k_max_notes_file_bytes = 1024 * 1024;
        if (info.size() > k_max_notes_file_bytes)
        {
            cmd.failWith(
                context.m_output, ExitCode::UsageError,
                u"Notes file '%1' is too large (maximum 1 MiB)."_s.arg(
                    raw_path));
            return;
        }
        QFile file(file_path);
        if (!file.open(QIODevice::ReadOnly))
        {
            cmd.failWith(context.m_output, ExitCode::GeneralFailure,
                         u"Failed to read notes file '%1': %2"_s.arg(
                             raw_path, file.errorString()));
            return;
        }
        const QByteArray raw_bytes = file.read(k_max_notes_file_bytes + 1);
        if (file.error() != QFileDevice::NoError)
        {
            cmd.failWith(context.m_output, ExitCode::GeneralFailure,
                         u"Failed to read notes file '%1': %2"_s.arg(
                             raw_path, file.errorString()));
            return;
        }
        if (raw_bytes.size() > k_max_notes_file_bytes)
        {
            cmd.failWith(
                context.m_output, ExitCode::UsageError,
                u"Notes file '%1' is too large (maximum 1 MiB)."_s.arg(
                    raw_path));
            return;
        }
        QStringDecoder utf8_decoder(QStringDecoder::Utf8,
                                    QStringConverter::Flag::Stateless);
        text = utf8_decoder.decode(raw_bytes);
        if (utf8_decoder.hasError())
        {
            cmd.failWith(context.m_output, ExitCode::UsageError,
                         u"Notes file '%1' is not valid UTF-8."_s.arg(
                             raw_path));
            return;
        }
    }

    if (const auto res = InstanceOperations::setInstanceNotes(*inst, text); !res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output, {{u"id"_s, inst->id()}, {u"notes"_s, text}},
        (clear || text.isEmpty())
            ? u"Cleared notes for instance '%1'."_s.arg(inst->id())
            : u"Updated notes for instance '%1'."_s.arg(inst->id()));
}

void handleComponentList(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    const auto comps = InstanceOperations::listComponents(*inst);
    if (!comps)
    {
        cmd.failWith(context.m_output, comps.error());
        return;
    }

    if (context.m_output->isJson())
    {
        QJsonArray arr;
        for (const auto& comp : comps.value())
        {
            arr.append(componentToJson(comp));
        }
        context.m_output->writeJson(QJsonObject{
            {u"id"_s, inst->id()},
            {u"components"_s, arr},
        });
    }
    else if (!comps.value().isEmpty())
    {
        QList<QStringList> rows;
        rows.reserve(comps.value().size());
        for (const auto& comp : comps.value())
        {
            QStringList flags;
            if (!comp.enabled)
            {
                flags.append(u"disabled"_s);
            }
            if (comp.important)
            {
                flags.append(u"important"_s);
            }
            if (comp.custom)
            {
                flags.append(u"custom"_s);
            }
            if (comp.dependency_only)
            {
                flags.append(u"dependency"_s);
            }
            rows.append({
                comp.uid,
                comp.name.isEmpty() ? u"-"_s : comp.name,
                comp.version.isEmpty() ? u"-"_s : comp.version,
                flags.isEmpty() ? u"-"_s : flags.join(u","_s),
            });
        }
        writeAlignedTable(*context.m_output,
                          {u"UID"_s, u"NAME"_s, u"VERSION"_s, u"FLAGS"_s},
                          rows);
    }
    cmd.finish(ExitCode::Success);
}

void handleComponentRemove(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    const auto res = InstanceOperations::removeComponent(
        *inst, context.m_args.m_positional.at(1));
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output,
        {{u"id"_s, inst->id()}, {u"uid"_s, res.value()}, {u"removed"_s, true}},
        u"Removed component '%1' from instance '%2'."_s.arg(res.value(),
                                                            inst->id()));
}

void handleSettingGet(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    if (context.m_args.m_positional.size() >= 2)
    {
        const auto res = InstanceOperations::getInstanceSetting(
            *inst, context.m_args.m_positional.at(1));
        if (!res)
        {
            cmd.failWith(context.m_output, res.error());
            return;
        }
        cmd.finishOutput(
            context.m_output,
            {{u"id"_s, inst->id()}, {u"setting"_s, settingToJson(res.value())}},
            u"%1: %2 (%3)"_s.arg(
                res.value().cli_key,
                settingVariantToPlain(res.value().type, res.value().value),
                res.value().overridden ? u"overridden"_s : u"default"_s));
        return;
    }

    const auto all = InstanceOperations::getAllInstanceSettings(*inst);
    if (!all)
    {
        cmd.failWith(context.m_output, all.error());
        return;
    }

    if (context.m_output->isJson())
    {
        context.m_output->writeJson(QJsonObject{
            {u"id"_s, inst->id()},
            {u"settings"_s, settingsToJsonArray(all.value())},
        });
    }
    else
    {
        QList<QStringList> rows;
        rows.reserve(all.value().size());
        for (const auto& entry : all.value())
        {
            const QString value_str =
                settingVariantToPlain(entry.type, entry.value);
            rows.append({
                entry.cli_key,
                value_str.isEmpty() ? u"-"_s : value_str,
                entry.overridden ? u"overridden"_s : u"default"_s,
            });
        }
        writeAlignedTable(*context.m_output,
                          {u"KEY"_s, u"VALUE"_s, u"SOURCE"_s}, rows);
    }
    cmd.finish(ExitCode::Success);
}

void handleSettingSet(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    QStringList cleared_keys;
    const auto res = InstanceOperations::setInstanceSetting(
        *inst, context.m_args.m_positional.at(1),
        context.m_args.m_positional.at(2), context.m_original_cwd,
        &cleared_keys);
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    if (!cleared_keys.isEmpty())
    {
        context.m_output->writeStatus(
            u"Cleared inactive saved settings: %1"_s.arg(
                cleared_keys.join(u", "_s)));
    }

    cmd.finishOutput(
        context.m_output,
        {{u"id"_s, inst->id()}, {u"setting"_s, settingToJson(res.value())}},
        u"Set '%1' on instance '%2' to '%3'."_s.arg(
            res.value().cli_key, inst->id(),
            settingVariantToPlain(res.value().type, res.value().value)));
}

void handleSettingReset(InstanceCommandBase& cmd, const Context& context)
{
    const bool all = context.m_args.hasOption(u"all"_s);
    const bool has_key = context.m_args.m_positional.size() >= 2;
    if (all == has_key)
    {
        cmd.failWith(context.m_output, ExitCode::UsageError,
                     u"Specify either '<key>' or '--all', not both."_s);
        return;
    }

    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    if (all)
    {
        const auto res = InstanceOperations::resetAllInstanceSettings(*inst);
        if (!res)
        {
            cmd.failWith(context.m_output, res.error());
            return;
        }
        cmd.finishOutput(
            context.m_output,
            {{u"id"_s, inst->id()},
             {u"settings"_s, settingsToJsonArray(res.value())}},
            u"Reset all per-instance settings for '%1' to global defaults."_s
                .arg(inst->id()));
        return;
    }

    const auto res = InstanceOperations::resetInstanceSetting(
        *inst, context.m_args.m_positional.at(1));
    if (!res)
    {
        cmd.failWith(context.m_output, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output,
        {{u"id"_s, inst->id()}, {u"setting"_s, settingToJson(res.value())}},
        u"Reset '%1' on instance '%2' to default (%3)."_s.arg(
            res.value().cli_key, inst->id(),
            settingVariantToPlain(res.value().type, res.value().value)));
}

void handleShortcut(InstanceCommandBase& cmd, const Context& context)
{
    const auto inst = cmd.requireInstance(context);
    if (!inst)
    {
        return;
    }

    DesktopShortcut::Options opts;
    if (context.m_args.hasOption(u"output"_s))
    {
        const QString raw_output = context.m_args.optionValue(u"output"_s);
        if (raw_output.trimmed().isEmpty())
        {
            cmd.failWith(context.m_output, ExitCode::UsageError,
                         u"Output directory must not be empty."_s);
            return;
        }
        opts.directory = resolveUserPath(raw_output, context.m_original_cwd);
        const QFileInfo dir_info(opts.directory);
        if (!dir_info.exists())
        {
            cmd.failWith(context.m_output, ExitCode::NotFound,
                         u"Target directory '%1' does not exist."_s.arg(
                             raw_output));
            return;
        }
        if (!dir_info.isDir())
        {
            cmd.failWith(context.m_output, ExitCode::UsageError,
                         u"Output path '%1' is not a directory."_s.arg(
                             raw_output));
            return;
        }
    }
    opts.executable_path = cmd.executablePath(context);
    opts.data_dir = cmd.customDataDir(context);
    opts.is_flatpak = cmd.isFlatpak(context);

    const auto res = DesktopShortcut::create(*inst, opts);
    if (!res)
    {
        cmd.failWith(context.m_output, ExitCode::GeneralFailure, res.error());
        return;
    }

    cmd.finishOutput(
        context.m_output,
        {{u"id"_s, inst->id()},
         {u"name"_s, inst->name()},
         {u"path"_s, res.value()}},
        u"Created desktop shortcut: %1"_s.arg(res.value()));
}

class InstanceCreateCommand : public InstanceCommandBase
{
    Q_OBJECT

public:
    explicit InstanceCreateCommand(const InstanceCommandDeps* deps,
                                   QObject* parent = nullptr)
        : InstanceCommandBase(deps, parent),
          m_loader(this),
          m_interrupt_watcher(this)
    {
        connect(&m_loader, &MetaVersionListLoader::completed, this,
                &InstanceCreateCommand::onMetaListLoaded);
        connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
                &InstanceCreateCommand::onInterrupted);
    }

    ~InstanceCreateCommand() override
    {
        cleanup();
    }

    QString action() const override
    {
        return u"create"_s;
    }

    QString summary() const override
    {
        return u"Create a new vanilla or modded instance"_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"name"_s, u"Display name for the new instance"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"minecraft"_s, u'm', u"version"_s,
             u"Minecraft version (required)"_s, false},
            {u"loader"_s, u'l', u"name"_s,
             u"Mod loader (forge, neoforge, fabric, quilt, liteloader)"_s,
             false},
            {u"loader-version"_s, QChar(), u"version"_s,
             u"Specific mod loader version (defaults to recommended/latest)"_s,
             false},
            {u"group"_s, u'g', u"name"_s, u"Instance group name"_s, false},
            {u"icon"_s, u'i', u"key"_s, u"Instance icon key (default: default)"_s,
             false},
            {u"offline"_s, QChar(), QString(),
             u"Use only locally cached version metadata"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_context = context;
        m_aborted = false;
        cleanup();
        m_mc_version.reset();
        m_loader_desc = nullptr;
        m_stage = Stage::Idle;

        auto* list = requireInstances(context);
        if (!list)
        {
            return;
        }
        auto* index = metaIndex(context);
        if (!index)
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Metadata index is unavailable."_s);
            return;
        }

        const auto valid_name = InstanceOperations::validateInstanceName(
            context.m_args.m_positional.first());
        if (!valid_name)
        {
            failWith(context.m_output, ExitCode::UsageError,
                     valid_name.error());
            return;
        }
        m_name = valid_name.value();

        m_mc_requested = context.m_args.optionValue(u"minecraft"_s).trimmed();
        if (m_mc_requested.isEmpty())
        {
            failWith(context.m_output, ExitCode::UsageError,
                     u"Option '--minecraft <version>' is required."_s);
            return;
        }

        const bool has_loader = context.m_args.hasOption(u"loader"_s);
        if (context.m_args.hasOption(u"loader-version"_s) && !has_loader)
        {
            failWith(context.m_output, ExitCode::UsageError,
                     u"Option '--loader-version' requires '--loader'."_s);
            return;
        }
        m_loader_requested.clear();
        if (has_loader)
        {
            const QString loader_arg = context.m_args.optionValue(u"loader"_s);
            m_loader_desc = InstanceOperations::findModLoader(loader_arg);
            if (!m_loader_desc)
            {
                failWith(context.m_output, ExitCode::UsageError,
                         u"Unknown mod loader '%1'. Supported loaders: forge, "
                         "neoforge, fabric, quilt, liteloader."_s.arg(
                             loader_arg));
                return;
            }
            if (!InstanceOperations::isLoaderCompatibleWithMinecraft(
                    *m_loader_desc, m_mc_requested))
            {
                failWith(
                    context.m_output, ExitCode::UsageError,
                    u"Mod loader '%1' is not supported for Minecraft %2."_s.arg(
                        QString::fromLatin1(m_loader_desc->name),
                        m_mc_requested));
                return;
            }
            m_loader_requested =
                context.m_args.optionValue(u"loader-version"_s).trimmed();
            if (context.m_args.hasOption(u"loader-version"_s) &&
                m_loader_requested.isEmpty())
            {
                failWith(context.m_output, ExitCode::UsageError,
                         u"Option '--loader-version' must not be empty."_s);
                return;
            }
        }

        m_group.clear();
        if (context.m_args.hasOption(u"group"_s))
        {
            const auto valid_group = InstanceOperations::validateGroupName(
                context.m_args.optionValue(u"group"_s));
            if (!valid_group)
            {
                failWith(context.m_output, ExitCode::UsageError,
                         valid_group.error());
                return;
            }
            m_group = valid_group.value();
        }

        m_icon = u"default"_s;
        if (context.m_args.hasOption(u"icon"_s))
        {
            m_icon = context.m_args.optionValue(u"icon"_s);
            if (!requireValidIcon(context, m_icon))
            {
                return;
            }
        }

        m_net_mode = context.m_args.hasOption(u"offline"_s)
                         ? Net::Mode::Offline
                         : Net::Mode::Online;
        m_interrupt_watcher.install();
        m_stage = Stage::LoadingMinecraft;
        loadMetaList(u"net.minecraft"_s, u"Minecraft"_s);
    }

private Q_SLOTS:
    void onMetaListLoaded(bool network_failed, bool aborted,
                          QString error_message)
    {
        if (m_aborted)
        {
            return;
        }
        if (aborted)
        {
            cleanup();
            failWith(
                m_context.m_output, ExitCode::GeneralFailure,
                error_message.isEmpty() ? u"Metadata download aborted."_s
                                        : error_message,
                QJsonObject{{u"reason"_s, u"cancelled"_s}});
            return;
        }
        const auto list = m_loader.list();
        const bool loading_mc = m_stage == Stage::LoadingMinecraft;
        const QString label = loading_mc
                                  ? u"Minecraft"_s
                                  : QString::fromLatin1(m_loader_desc->name);
        if (!list || list->versions().isEmpty())
        {
            cleanup();
            failMissingMetaList(m_context.m_output, label, network_failed,
                                error_message);
            return;
        }
        if (loading_mc)
        {
            auto mc_res = InstanceOperations::selectComponentVersion(
                *list, u"net.minecraft", {}, m_mc_requested);
            if (!mc_res)
            {
                cleanup();
                failVersionSelection(m_context.m_output, *list, m_mc_requested,
                                     mc_res.error(), network_failed,
                                     error_message);
                return;
            }
            m_mc_version = std::move(mc_res).value();
            if (!m_loader_desc)
            {
                startCreationTask({});
                return;
            }
            m_stage = Stage::LoadingLoader;
            loadMetaList(QString::fromLatin1(m_loader_desc->uid),
                         QString::fromLatin1(m_loader_desc->name));
            return;
        }

        auto loader_res = InstanceOperations::selectComponentVersion(
            *list, QString::fromLatin1(m_loader_desc->uid), m_mc_requested,
            m_loader_requested);
        if (!loader_res)
        {
            cleanup();
            failVersionSelection(m_context.m_output, *list, m_loader_requested,
                                 loader_res.error(), network_failed,
                                 error_message);
            return;
        }
        startCreationTask(std::move(loader_res).value());
    }

    void onStagingFinished()
    {
        if (m_aborted)
        {
            return;
        }
        m_interrupt_watcher.uninstall();
        finishStagedInstance(m_context, m_staging_task.get());
    }

    void onInterrupted()
    {
        if (m_aborted)
        {
            return;
        }
        m_aborted = true;
        abortAndCleanup();
        failWith(m_context.m_output, ExitCode::GeneralFailure,
                 u"Instance creation cancelled."_s,
                 QJsonObject{{u"reason"_s, u"cancelled"_s}});
    }

private:
    enum class Stage
    {
        Idle,
        LoadingMinecraft,
        LoadingLoader,
        Creating
    };

    void cleanup()
    {
        m_interrupt_watcher.uninstall();
        m_loader.reset();
        if (m_staging_task)
        {
            disconnect(m_staging_task.get(), nullptr, this, nullptr);
            if (m_staging_task->isRunning())
            {
                if (auto* staging =
                        qobject_cast<InstanceStaging*>(m_staging_task.get()))
                {
                    staging->cancelAndDestroyStaging();
                }
            }
            m_staging_task.reset();
        }
    }

    void abortAndCleanup()
    {
        m_interrupt_watcher.uninstall();
        m_loader.abort();
        if (m_staging_task)
        {
            disconnect(m_staging_task.get(), nullptr, this, nullptr);
            if (auto* staging =
                    qobject_cast<InstanceStaging*>(m_staging_task.get()))
            {
                staging->cancelAndDestroyStaging();
            }
            else if (m_staging_task->isRunning() && m_staging_task->canAbort())
            {
                m_staging_task->abort();
            }
            m_staging_task.reset();
        }
    }

    void loadMetaList(const QString& uid, const QString& label)
    {
        if (m_net_mode == Net::Mode::Online)
        {
            m_context.m_output->writeStatus(
                u"Loading %1 version list..."_s.arg(label));
        }
        m_loader.load(metaIndex(m_context)->get(uid), m_net_mode);
    }

    void startCreationTask(BaseVersionPtr loader_ver)
    {
        m_stage = Stage::Creating;
        VanillaCreationTask* task =
            (m_loader_desc && loader_ver)
                ? new VanillaCreationTask(
                      m_mc_version, QString::fromLatin1(m_loader_desc->uid),
                      std::move(loader_ver))
                : new VanillaCreationTask(m_mc_version);
        task->setName(m_name);
        task->setGroup(m_group);
        task->setIcon(m_icon);

        m_staging_task.reset(instances(m_context)->wrapInstanceTask(task));
        connect(m_staging_task.get(), &Task::finished, this,
                &InstanceCreateCommand::onStagingFinished);
        m_staging_task->start();
    }

    Context m_context;
    MetaVersionListLoader m_loader;
    InterruptWatcher m_interrupt_watcher;
    unique_qobject_ptr<Task> m_staging_task;
    Stage m_stage = Stage::Idle;
    Net::Mode m_net_mode = Net::Mode::Online;
    bool m_aborted = false;
    QString m_name;
    QString m_mc_requested;
    QString m_loader_requested;
    QString m_group;
    QString m_icon;
    BaseVersionPtr m_mc_version;
    const InstanceOperations::ModLoaderDescriptor* m_loader_desc = nullptr;
};

class InstanceCopyCommand : public InstanceCommandBase
{
    Q_OBJECT

public:
    explicit InstanceCopyCommand(const InstanceCommandDeps* deps,
                                 QObject* parent = nullptr)
        : InstanceCommandBase(deps, parent), m_interrupt_watcher(this)
    {
        connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
                &InstanceCopyCommand::onInterrupted);
    }

    ~InstanceCopyCommand() override
    {
        cleanup();
    }

    QString action() const override
    {
        return u"copy"_s;
    }

    QString summary() const override
    {
        return u"Copy an existing instance"_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"source"_s, u"Source instance ID, name, or id:<ID>"_s, true,
             false},
            {u"name"_s, u"Display name for the copied instance"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"group"_s, u'g', u"name"_s,
             u"Group for the copied instance (default: source group)"_s, false},
            {u"icon"_s, u'i', u"key"_s,
             u"Icon key for the copied instance (default: source icon)"_s,
             false},
            {u"no-saves"_s, QChar(), QString(), u"Do not copy world saves"_s,
             false},
            {u"keep-playtime"_s, QChar(), QString(),
             u"Preserve play time statistics"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_context = context;
        m_aborted = false;
        cleanup();

        InstanceList* list = nullptr;
        const auto source = requireInstance(context, &list);
        if (!source)
        {
            return;
        }
        if (!source->isValid())
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Source instance '%1' is not valid."_s.arg(source->id()));
            return;
        }

        const auto valid_name = InstanceOperations::validateInstanceName(
            context.m_args.m_positional.at(1));
        if (!valid_name)
        {
            failWith(context.m_output, ExitCode::UsageError,
                     valid_name.error());
            return;
        }

        QString group = list->getInstanceGroup(source->id());
        if (context.m_args.hasOption(u"group"_s))
        {
            const auto valid_group = InstanceOperations::validateGroupName(
                context.m_args.optionValue(u"group"_s));
            if (!valid_group)
            {
                failWith(context.m_output, ExitCode::UsageError,
                         valid_group.error());
                return;
            }
            group = valid_group.value();
        }

        QString icon = source->iconKey();
        if (context.m_args.hasOption(u"icon"_s))
        {
            icon = context.m_args.optionValue(u"icon"_s);
            if (!requireValidIcon(context, icon))
            {
                return;
            }
        }

        m_source_id = source->id();
        auto* task = new InstanceCopyTask(
            source, !context.m_args.hasOption(u"no-saves"_s),
            context.m_args.hasOption(u"keep-playtime"_s));
        task->setName(valid_name.value());
        task->setGroup(group);
        task->setIcon(icon);

        m_staging_task.reset(list->wrapInstanceTask(task));
        connect(m_staging_task.get(), &Task::finished, this,
                &InstanceCopyCommand::onCopyFinished);
        m_interrupt_watcher.install();
        m_staging_task->start();
    }

private Q_SLOTS:
    void onCopyFinished()
    {
        if (m_aborted)
        {
            return;
        }
        m_interrupt_watcher.uninstall();
        finishStagedInstance(m_context, m_staging_task.get(), m_source_id);
    }

    void onInterrupted()
    {
        if (m_aborted)
        {
            return;
        }
        m_aborted = true;
        abortAndCleanup();
        failWith(m_context.m_output, ExitCode::GeneralFailure,
                 u"Instance copy cancelled."_s,
                 QJsonObject{{u"reason"_s, u"cancelled"_s}});
    }

private:
    void cleanup()
    {
        m_interrupt_watcher.uninstall();
        if (m_staging_task)
        {
            disconnect(m_staging_task.get(), nullptr, this, nullptr);
            if (m_staging_task->isRunning())
            {
                if (auto* staging =
                        qobject_cast<InstanceStaging*>(m_staging_task.get()))
                {
                    staging->cancelAndDestroyStaging();
                }
            }
            m_staging_task.reset();
        }
    }

    void abortAndCleanup()
    {
        m_interrupt_watcher.uninstall();
        if (m_staging_task)
        {
            disconnect(m_staging_task.get(), nullptr, this, nullptr);
            if (auto* staging =
                    qobject_cast<InstanceStaging*>(m_staging_task.get()))
            {
                staging->cancelAndDestroyStaging();
            }
            else if (m_staging_task->isRunning() && m_staging_task->canAbort())
            {
                m_staging_task->abort();
            }
            m_staging_task.reset();
        }
    }

    Context m_context;
    QString m_source_id;
    InterruptWatcher m_interrupt_watcher;
    unique_qobject_ptr<Task> m_staging_task;
    bool m_aborted = false;
};

class InstanceDeleteCommand : public InstanceCommandBase
{
    Q_OBJECT

public:
    using InstanceCommandBase::InstanceCommandBase;

    ~InstanceDeleteCommand() override
    {
        detachInstances();
    }

    QString action() const override
    {
        return u"delete"_s;
    }

    QString summary() const override
    {
        return u"Delete an instance (moves to trash by default)"_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID, name, or id:<ID>"_s, true, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        return {
            {u"yes"_s, u'y', QString(), u"Confirm deletion (required)"_s, false},
            {u"permanent"_s, QChar(), QString(),
             u"Permanently delete instead of moving to trash"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_context = context;
        detachInstances();

        InstanceList* list = nullptr;
        const auto inst = requireInstance(context, &list);
        if (!inst)
        {
            return;
        }

        m_target_id = inst->id();
        m_target_name = inst->name();
        m_permanent = context.m_args.hasOption(u"permanent"_s);

        if (!context.m_args.hasOption(u"yes"_s))
        {
            failWith(
                context.m_output, ExitCode::UserActionNeeded,
                u"Refusing to %1 instance '%2' ('%3') without --yes."_s.arg(
                    m_permanent ? u"permanently delete"_s : u"trash"_s,
                    m_target_id, m_target_name),
                QJsonObject{{u"id"_s, m_target_id},
                            {u"name"_s, m_target_name},
                            {u"permanent"_s, m_permanent}});
            return;
        }

        m_instances = list;
        bool started = false;
        if (m_permanent)
        {
            connect(list, &InstanceList::deleteInstanceFinished, this,
                    &InstanceDeleteCommand::onDeleteFinished);
            started = list->deleteInstance(m_target_id);
        }
        else
        {
            connect(list, &InstanceList::trashInstanceFinished, this,
                    &InstanceDeleteCommand::onTrashFinished);
            started = list->trashInstance(m_target_id);
        }

        if (!started)
        {
            detachInstances();
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Failed to start deletion of instance '%1'."_s.arg(
                         m_target_id));
        }
    }

private Q_SLOTS:
    void onDeleteFinished(QString id, bool ok)
    {
        handleRemovalDone(id, ok, {});
    }

    void onTrashFinished(QString id, bool ok, QString trashed_location)
    {
        handleRemovalDone(id, ok, trashed_location);
    }

private:
    void detachInstances()
    {
        if (m_instances)
        {
            disconnect(m_instances, nullptr, this, nullptr);
            m_instances.clear();
        }
    }

    void handleRemovalDone(const QString& id, bool ok,
                           const QString& trashed_location)
    {
        if (id != m_target_id)
        {
            return;
        }
        detachInstances();
        if (!ok)
        {
            failWith(
                m_context.m_output, ExitCode::GeneralFailure,
                m_permanent
                    ? u"Failed to permanently delete instance '%1'."_s.arg(
                          m_target_id)
                    : u"Failed to move instance '%1' to trash (pass "
                      "--permanent to delete permanently)."_s.arg(m_target_id));
            return;
        }
        QJsonObject obj{{u"id"_s, m_target_id},
                        {u"name"_s, m_target_name},
                        {u"permanent"_s, m_permanent},
                        {u"trashed"_s, !m_permanent}};
        if (!m_permanent && !trashed_location.isEmpty())
        {
            obj.insert(u"trashedLocation"_s, trashed_location);
        }
        finishOutput(
            m_context.m_output, obj,
            m_permanent
                ? u"Permanently deleted instance '%1'."_s.arg(m_target_id)
                : u"Moved instance '%1' to trash."_s.arg(m_target_id));
    }

    Context m_context;
    QPointer<InstanceList> m_instances;
    QString m_target_id;
    QString m_target_name;
    bool m_permanent = false;
};

class InstanceComponentModifyCommand : public InstanceCommandBase
{
    Q_OBJECT

public:
    InstanceComponentModifyCommand(bool is_add,
                                   const InstanceCommandDeps* deps,
                                   QObject* parent = nullptr)
        : InstanceCommandBase(deps, parent),
          m_is_add(is_add),
          m_loader(this),
          m_interrupt_watcher(this)
    {
        connect(&m_loader, &MetaVersionListLoader::completed, this,
                &InstanceComponentModifyCommand::onMetaListLoaded);
        connect(&m_interrupt_watcher, &InterruptWatcher::interrupted, this,
                &InstanceComponentModifyCommand::onInterrupted);
    }

    ~InstanceComponentModifyCommand() override
    {
        cleanup();
    }

    QString action() const override
    {
        return m_is_add ? u"component-add"_s : u"component-set"_s;
    }

    QString summary() const override
    {
        return m_is_add ? u"Add a component or mod loader to an instance"_s
                        : u"Change the version of an installed component"_s;
    }

    QList<ArgSpec> arguments() const override
    {
        return {
            {u"instance"_s, u"Instance ID, name, or id:<ID>"_s, true, false},
            {u"component"_s,
             m_is_add ? u"Component UID or alias (forge, neoforge, fabric, "
                        "quilt, liteloader)"_s
                      : u"Component UID or alias (minecraft, forge, neoforge, "
                        "fabric, quilt, liteloader)"_s,
             true, false},
            {u"version"_s,
             m_is_add
                 ? u"Component version (optional for supported mod loaders)"_s
                 : u"Target component version"_s,
             !m_is_add, false},
        };
    }

    QList<OptionSpec> options() const override
    {
        if (m_is_add)
        {
            return {
                {u"empty"_s, QChar(), QString(),
                 u"Create an empty custom patch component"_s, false},
                {u"name"_s, QChar(), u"name"_s,
                 u"Display name for an --empty component"_s, false},
                {u"offline"_s, QChar(), QString(),
                 u"Use only locally cached version metadata"_s, false},
            };
        }
        return {
            {u"offline"_s, QChar(), QString(),
             u"Use only locally cached version metadata"_s, false},
        };
    }

    bool changesData() const noexcept override
    {
        return true;
    }

    void start(const Context& context) override
    {
        m_context = context;
        m_aborted = false;
        cleanup();
        m_instance.reset();
        m_uid.clear();
        m_label.clear();
        m_mc_version.clear();
        m_requested_version.clear();

        const auto inst = requireInstance(context);
        if (!inst)
        {
            return;
        }

        const QString component = context.m_args.m_positional.at(1);
        const bool has_version = context.m_args.m_positional.size() >= 3;
        const bool empty = m_is_add && context.m_args.hasOption(u"empty"_s);
        const bool has_name = m_is_add && context.m_args.hasOption(u"name"_s);

        if (empty)
        {
            if (has_version)
            {
                failWith(context.m_output, ExitCode::UsageError,
                         u"Cannot specify '<version>' together with "
                         "'--empty'."_s);
                return;
            }
            if (context.m_args.hasOption(u"offline"_s))
            {
                failWith(context.m_output, ExitCode::UsageError,
                         u"Option '--offline' cannot be used together with "
                         "'--empty'."_s);
                return;
            }
            const QString display_name =
                has_name ? context.m_args.optionValue(u"name"_s) : component;
            const auto res = InstanceOperations::addEmptyComponent(
                *inst, component, display_name);
            if (!res)
            {
                failWith(context.m_output, res.error());
                return;
            }
            finishOutput(
                context.m_output,
                {{u"id"_s, inst->id()},
                 {u"uid"_s, res.value()},
                 {u"name"_s, display_name.trimmed()},
                 {u"empty"_s, true}},
                u"Added empty component '%1' to instance '%2'."_s.arg(
                    res.value(), inst->id()));
            return;
        }

        if (has_name)
        {
            failWith(context.m_output, ExitCode::UsageError,
                     u"Option '--name' is only valid together with "
                     "'--empty'."_s);
            return;
        }

        m_requested_version =
            has_version ? context.m_args.m_positional.at(2).trimmed()
                        : QString();
        if (has_version && m_requested_version.isEmpty())
        {
            failWith(context.m_output, ExitCode::UsageError,
                     u"Component version must not be empty."_s);
            return;
        }
        if (m_is_add && !has_version &&
            !InstanceOperations::findModLoader(component))
        {
            failWith(context.m_output, ExitCode::UsageError,
                     u"Version is required when adding component '%1'."_s.arg(
                         component));
            return;
        }

        const auto precheck = InstanceOperations::validateComponentChange(
            *inst, component, m_requested_version, !m_is_add, &m_mc_version);
        if (!precheck)
        {
            failWith(context.m_output, precheck.error());
            return;
        }
        m_uid = precheck.value();

        if (m_is_add && m_requested_version.isEmpty() && m_mc_version.isEmpty())
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Instance '%1' has no Minecraft version; specify a "
                     "loader version explicitly."_s.arg(inst->id()));
            return;
        }

        auto* index = metaIndex(context);
        if (!index)
        {
            failWith(context.m_output, ExitCode::GeneralFailure,
                     u"Metadata index is unavailable."_s);
            return;
        }

        const auto* loader = InstanceOperations::findModLoader(m_uid);
        m_label = (m_uid == "net.minecraft"_L1)
                      ? u"Minecraft"_s
                      : (loader ? QString::fromLatin1(loader->name) : m_uid);

        m_instance = inst;
        const Net::Mode mode = context.m_args.hasOption(u"offline"_s)
                                   ? Net::Mode::Offline
                                   : Net::Mode::Online;
        if (mode == Net::Mode::Online)
        {
            context.m_output->writeStatus(
                u"Loading %1 version list..."_s.arg(m_label));
        }
        m_interrupt_watcher.install();
        m_loader.load(index->get(m_uid), mode);
    }

private Q_SLOTS:
    void onMetaListLoaded(bool network_failed, bool aborted,
                          QString error_message)
    {
        if (m_aborted)
        {
            return;
        }
        const auto list = m_loader.list();
        const auto inst = m_instance;
        cleanup();
        if (aborted)
        {
            failWith(
                m_context.m_output, ExitCode::GeneralFailure,
                error_message.isEmpty() ? u"Metadata download aborted."_s
                                        : error_message,
                QJsonObject{{u"reason"_s, u"cancelled"_s}});
            return;
        }
        if (!list || list->versions().isEmpty())
        {
            failMissingMetaList(m_context.m_output, m_label, network_failed,
                                error_message);
            return;
        }
        auto selected = InstanceOperations::selectComponentVersion(
            *list, m_uid, m_mc_version, m_requested_version);
        if (!selected)
        {
            failVersionSelection(m_context.m_output, *list, m_requested_version,
                                 selected.error(), network_failed,
                                 error_message);
            return;
        }
        applyVersion(*inst, selected.value()->descriptor());
    }

    void onInterrupted()
    {
        if (m_aborted)
        {
            return;
        }
        m_aborted = true;
        m_interrupt_watcher.uninstall();
        m_loader.abort();
        m_instance.reset();
        failWith(m_context.m_output, ExitCode::GeneralFailure,
                 u"Component operation cancelled."_s,
                 QJsonObject{{u"reason"_s, u"cancelled"_s}});
    }

private:
    void cleanup()
    {
        m_interrupt_watcher.uninstall();
        m_loader.reset();
        m_instance.reset();
    }

    void applyVersion(MinecraftInstance& inst, const QString& version)
    {
        QStringList warnings;
        const auto res =
            m_is_add
                ? InstanceOperations::addComponent(inst, m_uid, version)
                : InstanceOperations::setComponentVersion(inst, m_uid, version,
                                                          &warnings);
        if (!res)
        {
            failWith(m_context.m_output, res.error());
            return;
        }
        for (const QString& warning : warnings)
        {
            m_context.m_output->writeStatus(warning);
        }
        QJsonObject obj{{u"id"_s, inst.id()},
                        {u"uid"_s, res.value()},
                        {u"version"_s, version}};
        if (m_is_add)
        {
            obj.insert(u"empty"_s, false);
        }
        finishOutput(
            m_context.m_output, obj,
            m_is_add
                ? u"Added component '%1' (%2) to instance '%3'."_s.arg(
                      res.value(), version, inst.id())
                : u"Set component '%1' on instance '%2' to '%3'."_s.arg(
                      res.value(), inst.id(), version));
    }

    bool m_is_add = false;
    Context m_context;
    MetaVersionListLoader m_loader;
    InterruptWatcher m_interrupt_watcher;
    InstancePtr m_instance;
    QString m_uid;
    QString m_label;
    QString m_mc_version;
    QString m_requested_version;
    bool m_aborted = false;
};

}  // namespace InstanceCommandsDetail

void registerInstanceCommands(Registry& registry,
                              const InstanceCommandDeps* deps)
{
    using namespace InstanceCommandsDetail;

    registry.addGroup(u"instance"_s, u"Manage Minecraft instances"_s);

    const QString allowed_keys_desc = u"Allowed keys: %1."_s.arg(
        InstanceOperations::allowedInstanceSettingKeys().join(u", "_s));
    const ArgSpec inst_arg = {u"instance"_s, u"Instance ID, name, or id:<ID>"_s,
                              true, false};

    SyncActionSpec sync_specs[] = {
        {"list"_L1,
         "List installed instances"_L1,
         false,
         {},
         {{u"group"_s, u'g', u"name"_s,
           u"Filter by group name (pass empty string for ungrouped)"_s, false}},
         &handleList,
         {}},
        {"rename"_L1,
         "Rename an instance"_L1,
         true,
         {inst_arg, {u"new-name"_s, u"New display name"_s, true, false}},
         {},
         &handleRename,
         {}},
        {"group"_L1,
         "Set or clear an instance's group"_L1,
         true,
         {inst_arg, {u"group"_s, u"Group name to assign"_s, false, false}},
         {{u"clear"_s, QChar(), QString(),
           u"Remove the instance from its group"_s, false}},
         &handleGroup,
         {}},
        {"icon"_L1,
         "Change an instance's icon"_L1,
         true,
         {inst_arg,
          {u"icon"_s, u"Built-in or custom icon key"_s, true, false}},
         {},
         &handleIcon,
         {}},
        {"notes"_L1,
         "Set or clear an instance's notes"_L1,
         true,
         {inst_arg, {u"text"_s, u"Notes text"_s, false, false}},
         {{u"file"_s, u'f', u"path"_s, u"Read notes text from a UTF-8 file"_s,
           false},
          {u"clear"_s, QChar(), QString(), u"Clear instance notes"_s, false}},
         &handleNotes,
         {}},
        {"component-list"_L1,
         "List components installed on an instance"_L1,
         false,
         {inst_arg},
         {},
         &handleComponentList,
         {}},
        {"component-remove"_L1,
         "Remove a component from an instance"_L1,
         true,
         {inst_arg, {u"component"_s, u"Component UID or alias"_s, true, false}},
         {},
         &handleComponentRemove,
         {}},
        {"setting-get"_L1,
         "Get one or all per-instance settings"_L1,
         false,
         {inst_arg,
          {u"key"_s, u"Setting key (omit to show all)"_s, false, false}},
         {},
         &handleSettingGet,
         allowed_keys_desc},
        {"setting-set"_L1,
         "Set a per-instance setting and enable its override"_L1,
         true,
         {inst_arg,
          {u"key"_s, u"Setting key"_s, true, false},
          {u"value"_s, u"New setting value"_s, true, false}},
         {},
         &handleSettingSet,
         allowed_keys_desc +
             u" Use '--' before values starting with '-' (such as JVM "
             "arguments)."_s},
        {"setting-reset"_L1,
         "Reset one or all per-instance settings to global defaults"_L1,
         true,
         {inst_arg, {u"key"_s, u"Setting key to reset"_s, false, false}},
         {{u"all"_s, QChar(), QString(),
           u"Reset all allowlisted per-instance settings"_s, false}},
         &handleSettingReset,
         allowed_keys_desc},
        {"shortcut"_L1,
         "Create a desktop shortcut for an instance"_L1,
         false,
         {inst_arg},
         {{u"output"_s, u'o', u"directory"_s,
           u"Target directory (defaults to the Desktop folder)"_s, false}},
         &handleShortcut,
         {}},
    };

    for (auto& spec : sync_specs)
    {
        registry.add(
            std::make_unique<SyncInstanceCommand>(std::move(spec), deps));
    }
    registry.add(std::make_unique<InstanceCreateCommand>(deps));
    registry.add(std::make_unique<InstanceCopyCommand>(deps));
    registry.add(std::make_unique<InstanceDeleteCommand>(deps));
    registry.add(std::make_unique<InstanceComponentModifyCommand>(false, deps));
    registry.add(std::make_unique<InstanceComponentModifyCommand>(true, deps));
}

}  // namespace Cli

#include "InstanceCommands.moc"
