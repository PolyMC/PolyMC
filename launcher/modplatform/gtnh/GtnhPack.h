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

#include "meta/Version.h"

#include <QJsonObject>
#include <QLatin1StringView>
#include <QString>
#include <QVector>

namespace Gtnh
{

inline constexpr QLatin1StringView k_meta_uid("com.gtnewhorizons.gtnh");

enum class Channel
{
    Release = 0,
    Beta = 1,
    Nightly = 2,
};

struct Download
{
    QString url;
    int min_java = 0;
    int max_java = 0;

    [[nodiscard]] QString javaLabel() const;
};

[[nodiscard]] Channel channelFor(const Meta::VersionPtr& version);
[[nodiscard]] QString channelLabel(Channel channel);
[[nodiscard]] QString versionLabel(const Meta::VersionPtr& version);
[[nodiscard]] bool newerVersion(const Meta::VersionPtr& left,
                                const Meta::VersionPtr& right);
[[nodiscard]] QVector<Download> parseDownloads(const QJsonObject& modpack);
[[nodiscard]] Download pickDownload(const QVector<Download>& downloads,
                                    int preferred_java);
[[nodiscard]] QString formatInfoHtml(const Meta::VersionPtr& version,
                                     const QJsonObject& modpack,
                                     const QString& package_note = {});

}  // namespace Gtnh
