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

#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

#include "minecraft/MinecraftInstance.h"
#include "settings/SettingsObject.h"

class LaunchTask;

struct ProfilerCommand
{
    QString m_program;
    QStringList m_arguments;
    QString m_ready_message;
};

using ProfilerCommandFn = ProfilerCommand (*)(const SettingsObject& settings,
                                              qint64 pid);

class BaseProfiler : public QObject
{
    Q_OBJECT
public:
    explicit BaseProfiler(SettingsObjectPtr settings, ProfilerCommandFn builder,
                          QObject* parent = nullptr);

public Q_SLOTS:
    void beginProfiling(LaunchTask* process);
    void abortProfiling();

Q_SIGNALS:
    void readyToLaunch(const QString& message);
    void abortLaunch(const QString& message);

private Q_SLOTS:
    void profilerStarted();
    void profilerFinished(int exit, QProcess::ExitStatus status);
    void profilerError(QProcess::ProcessError error);

private:
    SettingsObjectPtr m_settings;
    ProfilerCommandFn m_builder = nullptr;
    QProcess* m_profiler_process = nullptr;
    QString m_ready_message;
};

class BaseProfilerFactory
{
public:
    virtual ~BaseProfilerFactory() = default;

    [[nodiscard]] virtual QString name() const = 0;
    virtual void registerSettings(SettingsObjectPtr settings) = 0;
    virtual BaseProfiler* createProfiler(InstancePtr instance,
                                         QObject* parent = nullptr) = 0;
    virtual bool check(QString* error) = 0;
    virtual bool check(const QString& path, QString* error) = 0;

protected:
    SettingsObjectPtr m_global_settings;
};

class JProfilerFactory : public BaseProfilerFactory
{
public:
    [[nodiscard]] QString name() const override
    {
        return QStringLiteral("JProfiler");
    }
    void registerSettings(SettingsObjectPtr settings) override;
    BaseProfiler* createProfiler(InstancePtr instance,
                                 QObject* parent = nullptr) override;
    bool check(QString* error) override;
    bool check(const QString& path, QString* error) override;
};

class JVisualVMFactory : public BaseProfilerFactory
{
public:
    [[nodiscard]] QString name() const override
    {
        return QStringLiteral("JVisualVM");
    }
    void registerSettings(SettingsObjectPtr settings) override;
    BaseProfiler* createProfiler(InstancePtr instance,
                                 QObject* parent = nullptr) override;
    bool check(QString* error) override;
    bool check(const QString& path, QString* error) override;
};
