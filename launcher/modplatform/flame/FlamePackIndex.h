#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>
#include <QVector>

#include "Result.h"
#include "modplatform/ModTypes.h"

namespace Flame
{

struct ModpackAuthor
{
    QString name;
    QString url;
};

struct IndexedVersion
{
    int addonId = 0;
    int fileId = 0;
    QString version;
    QString mcVersion;
    QString downloadUrl;
    ModPlatform::ReleaseType releaseType = ModPlatform::ReleaseType::Unknown;
};

struct ModpackExtra
{
    QString websiteUrl;
    QString wikiUrl;
    QString issuesUrl;
    QString sourceUrl;
};

struct IndexedPack
{
    int addonId = 0;
    QString name;
    QString description;
    QList<ModpackAuthor> authors;
    QString logoName;
    QString logoUrl;

    bool versionsLoaded = false;
    bool thirdPartyDisabled = false;
    QVector<IndexedVersion> versions;

    bool extraInfoLoaded = false;
    ModpackExtra extra;
};

[[nodiscard]] Result<> loadIndexedPack(IndexedPack& pack,
                                       QJsonObject& object) noexcept;
void loadIndexedInfo(IndexedPack& pack, QJsonObject& object) noexcept;
[[nodiscard]] Result<> loadIndexedPackVersions(IndexedPack& pack,
                                               QJsonArray& array) noexcept;
}  // namespace Flame

Q_DECLARE_TYPEINFO(Flame::ModpackAuthor, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Flame::IndexedVersion, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Flame::ModpackExtra, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(Flame::IndexedPack, Q_RELOCATABLE_TYPE);
