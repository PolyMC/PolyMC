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

#include "LauncherServices.h"
#include "LibraryUtils.h"

#include <pmc/Result.h>

#include <QJsonValue>
#include <QLockFile>
#include <QString>
#include <QStringView>
#include <QTextStream>

#include <memory>

class MinecraftInstance;
class Task;
using InstancePtr = std::shared_ptr<MinecraftInstance>;

namespace Cli
{

class Runtime final : public LauncherServices
{
public:
    explicit Runtime(QString data_dir = {}, QTextStream* out = nullptr,
                     QTextStream* err = nullptr);
    ~Runtime() override;

    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    void setDataDir(QString dir);
    [[nodiscard]] const QString& dataDir();

    void setJson(bool enabled) noexcept
    {
        m_json = enabled;
    }
    [[nodiscard]] bool json() const noexcept
    {
        return m_json;
    }

    void setQuiet(bool enabled) noexcept
    {
        m_quiet = enabled;
    }
    [[nodiscard]] bool quiet() const noexcept
    {
        return m_quiet;
    }

    [[nodiscard]] bool isOtherInstanceRunning();
    [[nodiscard]] Result<> acquireWriteLock();

    [[nodiscard]] Result<> runTask(Task& task);
    [[nodiscard]] Result<InstancePtr> findInstance(QStringView query);

    void printLine(QStringView line);
    void printError(QStringView message);
    void printJson(const QJsonValue& value);
    int fail(QStringView message, int code = 1);

    // LauncherServices
    [[nodiscard]] std::shared_ptr<SettingsObject> settings() const override;
    [[nodiscard]] QNetworkAccessManager* network() override;
    [[nodiscard]] HttpMetaCache* metacache() override;
    [[nodiscard]] Meta::Index* metadataIndex() override;
    [[nodiscard]] InstanceList* instances() const override;
    [[nodiscard]] AccountList* accounts() const override;
    [[nodiscard]] JavaInstallList* javalist() override;

    [[nodiscard]] QString getJarPath(const QString& jar) override;
    [[nodiscard]] QString getPropertiesPath(const QString& file) override;
    [[nodiscard]] QString getMSAClientID() override;
    [[nodiscard]] QString getFlameAPIKey() override;
    [[nodiscard]] QString getUserAgent() override;
    [[nodiscard]] QString getUserAgentUncached() override;
    [[nodiscard]] Capabilities capabilities() const override;

    [[nodiscard]] const QString& chosenmango() const override;
    [[nodiscard]] const QString& detectedGLFWPath() override;
    [[nodiscard]] const QString& detectedOpenALPath() override;
    [[nodiscard]] const QString& detectedSDLPath() override;

    [[nodiscard]] QString resolveDefaultDataDir() const;
    [[nodiscard]] QString resolveInstanceDir() const;

private:
    [[nodiscard]] QString lockFilePath();
    void ensureDataDirResolved() const;
    void ensureLibrariesDetected();
    void ensurePlatformCapsDetected() const;
    void applyProxySettings();

    LauncherServices* m_prev_services = nullptr;
    QTextStream* m_out = nullptr;
    QTextStream* m_err = nullptr;
    QTextStream m_default_out;
    QTextStream m_default_err;

    bool m_json = false;
    bool m_quiet = false;
    bool m_has_explicit_dir = false;
    mutable QString m_data_dir;
    QString m_root_path;

    std::unique_ptr<QLockFile> m_lock;

    mutable std::shared_ptr<SettingsObject> m_settings;
    std::unique_ptr<QNetworkAccessManager> m_network;
    std::unique_ptr<HttpMetaCache> m_metacache;
    std::unique_ptr<Meta::Index> m_metadata_index;
    mutable std::unique_ptr<InstanceList> m_instances;
    mutable std::unique_ptr<AccountList> m_accounts;
    std::unique_ptr<JavaInstallList> m_javalist;

    bool m_libraries_detected = false;
    LibraryUtils::NativeLibraries m_native_libs;
    mutable bool m_platform_caps_detected = false;
    mutable bool m_gamemode_available = false;
    mutable QString m_chosen_mango;
};

}  // namespace Cli
