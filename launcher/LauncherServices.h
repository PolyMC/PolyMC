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

#include <QFlag>
#include <QString>

#include <stdint.h>

#include <memory>

class AccountList;
class HttpMetaCache;
class InstanceList;
class JavaInstallList;
class QNetworkAccessManager;
class SettingsObject;

namespace Meta
{
class Index;
}

class LauncherServices
{
public:
    enum Capability : uint32_t
    {
        None = 0,

        SupportsMSA = 1u << 0,
        SupportsFlame = 1u << 1,
        SupportsGameMode = 1u << 2,
        SupportsMangoHud = 1u << 3,
    };
    Q_DECLARE_FLAGS(Capabilities, Capability)

    virtual ~LauncherServices() = default;

    [[nodiscard]] static LauncherServices* current() noexcept;
    static void setCurrent(LauncherServices* services) noexcept;

    [[nodiscard]] virtual std::shared_ptr<SettingsObject> settings() const = 0;
    [[nodiscard]] virtual QNetworkAccessManager* network() = 0;
    [[nodiscard]] virtual HttpMetaCache* metacache() = 0;
    [[nodiscard]] virtual Meta::Index* metadataIndex() = 0;
    [[nodiscard]] virtual InstanceList* instances() const = 0;
    [[nodiscard]] virtual AccountList* accounts() const = 0;
    [[nodiscard]] virtual JavaInstallList* javalist() = 0;

    [[nodiscard]] virtual QString getJarPath(const QString& jar) = 0;
    [[nodiscard]] virtual QString getPropertiesPath(const QString& file) = 0;
    [[nodiscard]] virtual QString getMSAClientID() = 0;
    [[nodiscard]] virtual QString getFlameAPIKey() = 0;
    [[nodiscard]] virtual QString getUserAgent() = 0;
    [[nodiscard]] virtual QString getUserAgentUncached() = 0;
    [[nodiscard]] virtual Capabilities capabilities() const = 0;

    [[nodiscard]] virtual const QString& chosenmango() const = 0;
    [[nodiscard]] virtual const QString& detectedGLFWPath() = 0;
    [[nodiscard]] virtual const QString& detectedOpenALPath() = 0;
    [[nodiscard]] virtual const QString& detectedSDLPath() = 0;

    // Optional UI hooks (no-op in headless CLI).
    virtual void saveInstanceIcon(const QString& /*key*/,
                                  const QString& /*path*/,
                                  const char* /*format*/)
    {
    }
    virtual void importInstanceIcon(const QString& /*root*/,
                                    const QString& /*key*/)
    {
    }
    virtual void requestCloseAllWindows()
    {
    }
    virtual void requestShowMainWindow()
    {
    }
};

Q_DECLARE_OPERATORS_FOR_FLAGS(LauncherServices::Capabilities)

#define LAUNCHER_SERVICES (LauncherServices::current())
