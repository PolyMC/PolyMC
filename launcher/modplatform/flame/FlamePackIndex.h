#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMetaType>
#include <QString>
#include <QVector>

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
    QVector<IndexedVersion> versions;

    bool extraInfoLoaded = false;
    ModpackExtra extra;
};

void loadIndexedPack(IndexedPack& m, QJsonObject& obj);
void loadIndexedInfo(IndexedPack&, QJsonObject&);
void loadIndexedPackVersions(IndexedPack& m, QJsonArray& arr);
}  // namespace Flame

Q_DECLARE_METATYPE(Flame::IndexedPack)
