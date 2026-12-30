//
// Created by timoreo on 16/01/2022.
//

#pragma once

#include "modplatform/ModIndex.h"

#include "QObjectPtr.h"
#include <pmc/Result.h>
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>

class MinecraftInstance;

namespace FlameMod
{

[[nodiscard]] Result<> loadIndexedPack(ModPlatform::IndexedPack& pack,
                                       QJsonObject& object) noexcept;
void loadURLs(ModPlatform::IndexedPack& pack, QJsonObject& object) noexcept;
void loadBody(ModPlatform::IndexedPack& pack, QJsonObject& object) noexcept;
[[nodiscard]] Result<> loadIndexedPackVersions(
    ModPlatform::IndexedPack& pack, QJsonArray& array,
    MinecraftInstance* instance) noexcept;
[[nodiscard]] Result<ModPlatform::IndexedVersion> loadIndexedPackVersion(
    QJsonObject& object) noexcept;

}  // namespace FlameMod
