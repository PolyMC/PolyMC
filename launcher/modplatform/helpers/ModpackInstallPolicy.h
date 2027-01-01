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

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>

#include "QObjectPtr.h"
#include "Result.h"
#include "tasks/Task.h"

class Application;
class FetchFlameAPIKey;

namespace ModPlatform
{

enum class PromptMode
{
    Interactive,
    Headless,
};

struct BlockedModInfo
{
    QString name;
    QString url;
    QString target_folder;
};

struct UntrustedModInfo
{
    QString path;
    QStringList urls;
};

enum class ActionRequiredKind
{
    None,
    BlockedMods,
    UntrustedMods,
    MissingIndexFile,
    DangerousOverride,
    LoaderVersionRequired,
    ThirdPartyDownloadsDisabled,
    CurseForgeKeyRequired,
};

struct ModpackActionRequired
{
    ActionRequiredKind kind = ActionRequiredKind::None;
    QString message;
    QList<BlockedModInfo> blocked_mods;
    QList<UntrustedModInfo> untrusted_mods;
    QStringList available_loader_versions;

    [[nodiscard]] bool active() const noexcept
    {
        return kind != ActionRequiredKind::None;
    }
};

struct ModpackInstallPolicy
{
    PromptMode prompt_mode = PromptMode::Interactive;
    bool allow_blocked_mods = false;
    bool allow_untrusted_mods = false;
    bool allow_missing_index = false;
    bool fetch_curseforge_key = false;

    [[nodiscard]] bool isHeadless() const noexcept
    {
        return prompt_mode == PromptMode::Headless;
    }
};

enum class FlameKeyStatus
{
    Available,
    ConsentRequired,
    ShouldFetch,
    Unavailable,
};

[[nodiscard]] FlameKeyStatus checkHeadlessFlameKey(
    const QString& existing_key, const QString& fetch_url,
    bool fetch_consent) noexcept;
[[nodiscard]] QString curseForgeKeyNotice();
[[nodiscard]] ModpackActionRequired makeCurseForgeKeyRequiredAction();

// Ensures a CurseForge API key is available in headless mode. Succeeds when a
// key is already configured or fetched with explicit consent; otherwise fails
// with actionRequired(), wasAuthError(), or wasNetworkError() set.
class EnsureFlameKeyTask : public Task
{
    Q_OBJECT

public:
    EnsureFlameKeyTask(Application* app, bool fetch_consent,
                       QObject* parent = nullptr);
    EnsureFlameKeyTask(Application* app, bool fetch_consent, QUrl fetch_url,
                       QObject* parent = nullptr);
    ~EnsureFlameKeyTask() override;

    bool abort() override;

    [[nodiscard]] const ModpackActionRequired& actionRequired() const noexcept
    {
        return m_action_required;
    }
    [[nodiscard]] bool wasAuthError() const noexcept
    {
        return m_auth_error;
    }
    [[nodiscard]] bool wasNetworkError() const noexcept
    {
        return m_network_error;
    }

protected:
    void executeTask() override;

private Q_SLOTS:
    void onFetchFinished();

private:
    Application* m_app = nullptr;
    bool m_fetch_consent = false;
    QUrl m_fetch_url;
    unique_qobject_ptr<FetchFlameAPIKey> m_fetch_task;
    ModpackActionRequired m_action_required;
    bool m_auth_error = false;
    bool m_network_error = false;
};

// Collects files bundled under <gameroot>/{mods,jarmods,coremods} (including
// hidden entries) as paths relative to <gameroot>.
[[nodiscard]] QStringList collectBundledMods(const QString& gameroot);

// Collects bundled mods across all game root candidates in <staging_path>
// (primary_game_dir, ".minecraft", and "minecraft") so an archive cannot hide
// mods in an alternate game directory.
[[nodiscard]] QStringList collectBundledModsInStaging(
    const QString& staging_path, const QString& primary_game_dir);

}  // namespace ModPlatform

Q_DECLARE_TYPEINFO(ModPlatform::BlockedModInfo, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(ModPlatform::UntrustedModInfo, Q_RELOCATABLE_TYPE);
