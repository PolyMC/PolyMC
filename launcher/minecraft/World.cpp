// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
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
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include <QByteArray>
#include "Logging.h"
#include <QDir>
#include <QFile>
#include <QString>
#include <QDebug>
#include "World.h"

#include "ArchiveReader.h"
#include "GZip.h"
#include "NBT.h"
#include <FileSystem.h>
#include <MMCZip.h>

#include <QCoreApplication>

#include <limits>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

using std::nullopt;
using std::optional;

GameType::GameType(std::optional<int> original) : original(original)
{
    if (!original)
    {
        return;
    }
    switch (*original)
    {
        case 0:
            type = GameType::Survival;
            break;
        case 1:
            type = GameType::Creative;
            break;
        case 2:
            type = GameType::Adventure;
            break;
        case 3:
            type = GameType::Spectator;
            break;
        default:
            break;
    }
}

QString GameType::toTranslatedString() const
{
    switch (type)
    {
        case GameType::Survival:
            return QCoreApplication::translate("GameType", "Survival");
        case GameType::Creative:
            return QCoreApplication::translate("GameType", "Creative");
        case GameType::Adventure:
            return QCoreApplication::translate("GameType", "Adventure");
        case GameType::Spectator:
            return QCoreApplication::translate("GameType", "Spectator");
        default:
            break;
    }
    if (original)
    {
        return QCoreApplication::translate("GameType", "Unknown (%1)")
            .arg(*original);
    }
    return QCoreApplication::translate("GameType", "Undefined");
}

QString GameType::toLogString() const
{
    switch (type)
    {
        case GameType::Survival:
            return u"Survival"_s;
        case GameType::Creative:
            return u"Creative"_s;
        case GameType::Adventure:
            return u"Adventure"_s;
        case GameType::Spectator:
            return u"Spectator"_s;
        default:
            break;
    }
    if (original)
    {
        return u"Unknown (%1)"_s.arg(*original);
    }
    return u"Undefined"_s;
}

std::optional<NBT::Compound> parseLevelDat(const QByteArray& data) noexcept
{
    QByteArray output;
    if (!GZip::unzip(data, output))
    {
        return std::nullopt;
    }
    auto parsed = NBT::parse(output);
    if (!parsed)
    {
        qCWarning(lcMinecraft) << "Unable to parse level.dat:" << parsed.error();
        return std::nullopt;
    }
    if (!parsed.value().m_name.isEmpty())
    {
        return std::nullopt;
    }
    return std::move(parsed.value().m_compound);
}

Result<QByteArray> serializeLevelDat(const NBT::Compound& level) noexcept
{
    return NBT::serialize(level);
}

QString getLevelDatFromFS(const QFileInfo& file)
{
    const QDir world_dir(file.filePath());
    if (!file.isDir() || !world_dir.exists(u"level.dat"_s))
    {
        return QString();
    }
    return world_dir.absoluteFilePath(u"level.dat"_s);
}

QByteArray getLevelDatDataFromFS(const QFileInfo& file)
{
    const QString full_file_path = getLevelDatFromFS(file);
    if (full_file_path.isNull())
    {
        return QByteArray();
    }
    QFile level_file(full_file_path);
    if (!level_file.open(QIODevice::ReadOnly))
    {
        return QByteArray();
    }
    return level_file.readAll();
}

bool putLevelDatDataToFS(const QFileInfo& file, const QByteArray& data)
{
    const QString full_file_path = getLevelDatFromFS(file);
    if (full_file_path.isNull())
    {
        return false;
    }
    QByteArray compressed;
    if (!GZip::zip(data, compressed))
    {
        return false;
    }
    return FS::writeFile(full_file_path, compressed);
}

int64_t calculateWorldSize(const QFileInfo& file)
{
    if (file.isFile() && file.suffix() == "zip"_L1)
    {
        return file.size();
    }
    else if (file.isDir())
    {
        return FS::directorySize(file.absoluteFilePath());
    }
    return -1;
}

World::World(const QFileInfo& file)
{
    repath(file);
}

void World::repath(const QFileInfo& file)
{
    m_containerFile = file;
    m_folderName = file.fileName();
    m_size = calculateWorldSize(file);
    m_iconFile = QString();
    if (file.isFile() && file.suffix() == "zip"_L1)
    {
        readFromZip(file);
    }
    else if (file.isDir())
    {
        const QFileInfo assumed_icon_path(file.absoluteFilePath() +
                                          u"/icon.png"_s);
        if (assumed_icon_path.exists())
        {
            m_iconFile = assumed_icon_path.absoluteFilePath();
        }
        readFromFS(file);
    }
}

bool World::resetIcon()
{
    if (m_iconFile.isNull())
    {
        return false;
    }
    if (QFile(m_iconFile).remove())
    {
        m_iconFile = QString();
        return true;
    }
    return false;
}

void World::readFromFS(const QFileInfo& file)
{
    const QByteArray bytes = getLevelDatDataFromFS(file);
    if (bytes.isEmpty())
    {
        is_valid = false;
        return;
    }
    const QString level_dat_path = getLevelDatFromFS(file);
    levelDatTime = level_dat_path.isEmpty()
                       ? file.lastModified()
                       : QFileInfo(level_dat_path).lastModified();
    loadFromLevelDat(bytes);
}

void World::readFromZip(const QFileInfo& file)
{
    Archive::Reader reader;
    if (!reader.open(file.absoluteFilePath(), Archive::ReadMode::ZipOnly))
    {
        is_valid = false;
        return;
    }

    int best_depth = std::numeric_limits<int>::max();
    QString best_location;
    QByteArray best_data;
    QDateTime best_time;

    Archive::EntryInfo info;
    QString error;
    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step != Archive::Reader::StepStatus::Entry)
        {
            break;
        }
        if (info.m_is_directory || info.m_is_symlink || info.m_is_hardlink)
        {
            if (!reader.skipEntry())
            {
                break;
            }
            continue;
        }

        QString entry = info.m_name;
        entry.replace(u'\\', u'/');
        while (entry.startsWith(u'/'))
        {
            entry.remove(0, 1);
        }
        const qsizetype slash = entry.lastIndexOf(u'/');
        const QString file_name = slash < 0 ? entry : entry.mid(slash + 1);
        if (file_name == "level.dat"_L1)
        {
            const QString folder =
                slash < 0 ? QString() : entry.left(slash + 1);
            const int depth = static_cast<int>(folder.count(u'/'));
            if (depth < best_depth)
            {
                if (auto data = reader.readEntryData())
                {
                    best_depth = depth;
                    best_location = folder;
                    best_data = std::move(data).value();
                    best_time = info.m_modified;
                    if (best_depth == 0)
                    {
                        break;
                    }
                    continue;
                }
            }
        }
        if (!reader.skipEntry())
        {
            break;
        }
    }

    if (best_depth == std::numeric_limits<int>::max())
    {
        is_valid = false;
        return;
    }

    m_containerOffsetPath = best_location;
    levelDatTime = best_time;
    loadFromLevelDat(best_data);
}

bool World::install(const QString& to, const QString& name)
{
    const QString final_path =
        FS::pathCombine(to, FS::dirNameFromString(m_actualName, to));
    if (!FS::ensureFolderPathExists(final_path))
    {
        return false;
    }
    bool ok = false;
    if (m_containerFile.isFile())
    {
        ok = MMCZip::extractDir(m_containerFile.absoluteFilePath(),
                                m_containerOffsetPath, final_path)
                 .has_value();
    }
    else if (m_containerFile.isDir())
    {
        const QString from = m_containerFile.filePath();
        ok = FS::copy(from, final_path).run();
    }

    if (ok && !name.isEmpty() && m_actualName != name)
    {
        const QFileInfo final_path_info(final_path);
        World new_world(final_path_info);
        if (new_world.isValid())
        {
            new_world.rename(name);
        }
    }
    return ok;
}

bool World::rename(const QString& to)
{
    if (m_containerFile.isFile())
    {
        return false;
    }

    auto data = getLevelDatDataFromFS(m_containerFile);
    if (data.isEmpty())
    {
        return false;
    }

    auto world_data = parseLevelDat(data);
    if (!world_data)
    {
        return false;
    }
    NBT::Tag* data_tag = world_data->find("Data", NBT::TagType::Compound);
    if (!data_tag || !data_tag->asCompound())
    {
        return false;
    }
    data_tag->asCompound()->set("LevelName", NBT::Tag::makeString(to));
    auto serialized = serializeLevelDat(*world_data);
    if (!serialized)
    {
        qCWarning(lcMinecraft)
            << "Unable to write level.dat:" << serialized.error();
        return false;
    }
    data = std::move(serialized).value();

    if (!putLevelDatDataToFS(m_containerFile, data))
    {
        return false;
    }

    m_actualName = to;

    QDir parent_dir(m_containerFile.absoluteFilePath());
    parent_dir.cdUp();
    const QString dir_name =
        FS::dirNameFromString(m_actualName, parent_dir.absolutePath());
    const QString new_path = parent_dir.absoluteFilePath(dir_name);
    if (new_path != m_containerFile.absoluteFilePath())
    {
        QFile container(m_containerFile.absoluteFilePath());
        if (!container.rename(new_path))
        {
            qCWarning(lcMinecraft) << "Failed to rename world directory"
                       << m_containerFile.absoluteFilePath() << "to" << new_path;
            return false;
        }
        m_containerFile = QFileInfo(new_path);
        m_folderName = m_containerFile.fileName();
        const QFileInfo assumed_icon_path(m_containerFile.absoluteFilePath() +
                                          u"/icon.png"_s);
        m_iconFile = assumed_icon_path.exists()
                         ? assumed_icon_path.absoluteFilePath()
                         : QString();
    }

    return true;
}

namespace
{

optional<QString> readString(const NBT::Compound& parent, const char* name)
{
    const NBT::Tag* named_value = parent.find(name);
    if (!named_value)
    {
        qCWarning(lcMinecraft)
            << "String NBT tag" << name << "could not be found.";
        return nullopt;
    }
    if (named_value->type() != NBT::TagType::String)
    {
        qCWarning(lcMinecraft)
            << "NBT tag" << name << "could not be converted to string.";
        return nullopt;
    }
    return named_value->asString();
}

optional<int64_t> readLong(const NBT::Compound& parent, const char* name)
{
    const NBT::Tag* named_value = parent.find(name);
    if (!named_value)
    {
        qCWarning(lcMinecraft)
            << "Long NBT tag" << name << "could not be found.";
        return nullopt;
    }
    if (named_value->type() != NBT::TagType::Long)
    {
        qCWarning(lcMinecraft)
            << "NBT tag" << name << "could not be converted to long.";
        return nullopt;
    }
    return named_value->asLong();
}

optional<int> readInt(const NBT::Compound& parent, const char* name)
{
    const NBT::Tag* named_value = parent.find(name);
    if (!named_value)
    {
        qCWarning(lcMinecraft)
            << "Int NBT tag" << name << "could not be found.";
        return nullopt;
    }
    if (named_value->type() != NBT::TagType::Int)
    {
        qCWarning(lcMinecraft)
            << "NBT tag" << name << "could not be converted to int.";
        return nullopt;
    }
    return named_value->asInt();
}

GameType readGameType(const NBT::Compound& parent, const char* name)
{
    return GameType(readInt(parent, name));
}

}  // namespace

void World::loadFromLevelDat(const QByteArray& data)
{
    const auto level_data = parseLevelDat(data);
    if (!level_data)
    {
        is_valid = false;
        return;
    }

    const NBT::Tag* value_ptr = level_data->find("Data", NBT::TagType::Compound);
    if (!value_ptr || !value_ptr->asCompound())
    {
        qCWarning(lcMinecraft)
            << "Unable to read NBT tags from " << m_folderName;
        is_valid = false;
        return;
    }

    is_valid = true;
    const NBT::Compound& compound = *value_ptr->asCompound();

    const auto name = readString(compound, "LevelName");
    m_actualName = name ? *name : m_folderName;

    const auto timestamp = readLong(compound, "LastPlayed");
    m_lastPlayed =
        timestamp ? QDateTime::fromMSecsSinceEpoch(*timestamp) : levelDatTime;

    m_gameType = readGameType(compound, "GameType");

    optional<int64_t> random_seed;
    const NBT::Tag* world_gen_value =
        compound.find("WorldGenSettings", NBT::TagType::Compound);
    if (world_gen_value && world_gen_value->asCompound())
    {
        random_seed = readLong(*world_gen_value->asCompound(), "seed");
    }
    if (!random_seed)
    {
        random_seed = readLong(compound, "RandomSeed");
    }
    m_randomSeed = random_seed ? *random_seed : 0;

    qCDebug(lcMinecraft) << "World Name:" << m_actualName;
    qCDebug(lcMinecraft) << "Last Played:" << m_lastPlayed.toString();
    if (random_seed)
    {
        qCDebug(lcMinecraft) << "Seed:" << *random_seed;
    }
    qCDebug(lcMinecraft) << "Size:" << m_size;
    qCDebug(lcMinecraft) << "GameType:" << m_gameType.toLogString();
}

bool World::replace(World& with)
{
    if (!with.isValid() || m_containerFile == with.m_containerFile)
    {
        return false;
    }
    if (!destroy())
    {
        return false;
    }
    const QString target_path =
        FS::pathCombine(m_containerFile.path(), with.m_folderName);
    const bool success =
        FS::copy(with.m_containerFile.filePath(), target_path).run();
    if (success)
    {
        repath(QFileInfo(target_path));
    }
    return success;
}

bool World::destroy()
{
    if (!is_valid)
    {
        return false;
    }
    if (m_containerFile.isDir() || m_containerFile.isFile() ||
        m_containerFile.isSymLink() || m_containerFile.isJunction())
    {
        return FS::deletePath(m_containerFile.absoluteFilePath());
    }
    return true;
}

bool World::operator==(const World& other) const
{
    return is_valid == other.is_valid && folderName() == other.folderName();
}
