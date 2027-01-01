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

#pragma once

#include "ApplicationMessage.h"
#include "cli/ExitCode.h"

#include <QChar>
#include <QList>
#include <QMap>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

class Application;

namespace Cli
{

class Output;

struct ArgSpec
{
    QString m_name;
    QString m_description;
    bool m_required = true;
    bool m_variadic = false;
};

struct OptionSpec
{
    QString m_long_name;
    QChar m_short_name;
    QString m_value_name;
    QString m_description;
    bool m_repeatable = false;
};

struct ParsedCommandArgs
{
    QStringList m_positional;
    QMap<QString, QStringList> m_options;
    bool m_from_legacy_flag = false;

    [[nodiscard]] bool hasOption(const QString& name) const;
    [[nodiscard]] QString optionValue(const QString& name,
                                      const QString& fallback = {}) const;
    [[nodiscard]] QStringList optionValues(const QString& name) const;
};

struct Context
{
    Application* m_app = nullptr;
    Output* m_output = nullptr;
    QString m_data_dir;
    QString m_original_cwd;
    bool m_other_instance_running = false;
    ParsedCommandArgs m_args;
};

class Command : public QObject
{
    Q_OBJECT

public:
    explicit Command(QObject* parent = nullptr);
    ~Command() override = default;

    [[nodiscard]] virtual QString group() const = 0;
    [[nodiscard]] virtual QString action() const;
    [[nodiscard]] virtual QString summary() const = 0;
    [[nodiscard]] virtual QString description() const;
    [[nodiscard]] virtual QList<ArgSpec> arguments() const;
    [[nodiscard]] virtual QList<OptionSpec> options() const;

    [[nodiscard]] virtual bool changesData() const noexcept = 0;
    [[nodiscard]] virtual bool changesData(
        const ParsedCommandArgs& args) const noexcept;
    [[nodiscard]] virtual bool needsLauncherSubsystems() const noexcept;
    [[nodiscard]] virtual bool supportsForwarding() const noexcept;
    [[nodiscard]] virtual bool supportsForwarding(
        const ParsedCommandArgs& args) const noexcept;

    [[nodiscard]] virtual bool handleAlreadyRunning(const Context& context,
                                                    ExitCode& out_code);
    [[nodiscard]] virtual std::optional<ApplicationMessage> buildForwardMessage(
        const Context& context) const;
    virtual void onForwarded(const Context& context,
                             const ApplicationMessage& message) const;

    virtual void start(const Context& context) = 0;

    [[nodiscard]] QString fullName() const;

Q_SIGNALS:
    void finished(Cli::ExitCode code);

protected:
    void finish(ExitCode code);

private:
    bool m_finished = false;
};

}  // namespace Cli
