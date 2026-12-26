//
// Created by timoreo on 16/01/2022.
//

#pragma once

#include "modplatform/ModIndex.h"

#include "BaseInstance.h"
#include "QObjectPtr.h"
#include "Result.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QNetworkAccessManager>

namespace FlameMod
{

[[nodiscard]] Result<> loadIndexedPack(ModPlatform::IndexedPack& pack,
                                       QJsonObject& object);
void loadURLs(ModPlatform::IndexedPack& pack, QJsonObject& object);
void loadBody(ModPlatform::IndexedPack& pack, QJsonObject& object);
[[nodiscard]] Result<> loadIndexedPackVersions(ModPlatform::IndexedPack& pack,
                                               QJsonArray& array,
                                               BaseInstance* instance);
[[nodiscard]] Result<ModPlatform::IndexedVersion> loadIndexedPackVersion(
    QJsonObject& object);

}  // namespace FlameMod
