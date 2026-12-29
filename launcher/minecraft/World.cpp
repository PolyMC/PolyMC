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

Result<NBT::Compound> parseLevelDat(const QByteArray& data) noexcept
{
    const auto output = GZip::unzip(data);
    if (!output)
    {
        return Unexpected(u"Failed to decompress level.dat."_s);
    }
    auto parsed = NBT::parse(output.value());
    if (!parsed)
    {
        return Unexpected(u"Unable to parse level.dat: "_s + parsed.error());
    }
    if (!parsed.value().m_name.isEmpty())
    {
        return Unexpected(u"Unexpected root tag name in level.dat."_s);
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

Result<QByteArray> getLevelDatDataFromFS(const QFileInfo& file)
{
    const QString full_file_path = getLevelDatFromFS(file);
    if (full_file_path.isNull())
    {
        return Unexpected(u"No level.dat found in %1."_s.arg(file.filePath()));
    }
    return FS::read(full_file_path);
}

Result<> putLevelDatDataToFS(const QFileInfo& file, const QByteArray& data)
{
    const QString full_file_path = getLevelDatFromFS(file);
    if (full_file_path.isNull())
    {
        return Unexpected(u"No level.dat found in %1."_s.arg(file.filePath()));
    }
    const auto compressed = GZip::zip(data);
    if (!compressed)
    {
        return Unexpected(compressed.error());
    }
    return FS::write(full_file_path, compressed.value());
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

Result<World> World::fromPath(const QFileInfo& file)
{
    World world;
    world.m_containerFile = file;
    world.m_folderName = file.fileName();
    world.m_size = calculateWorldSize(file);
    if (file.isFile() && file.suffix() == "zip"_L1)
    {
        if (auto res = world.readFromZip(file); !res)
        {
            return Unexpected(std::move(res).error());
        }
        return world;
    }
    if (file.isDir())
    {
        const QFileInfo assumed_icon_path(file.absoluteFilePath() +
                                          u"/icon.png"_s);
        if (assumed_icon_path.exists())
        {
            world.m_iconFile = assumed_icon_path.absoluteFilePath();
        }
        if (auto res = world.readFromFS(file); !res)
        {
            return Unexpected(std::move(res).error());
        }
        return world;
    }
    return Unexpected(
        u"Path is neither a world folder nor a .zip archive: %1"_s.arg(
            file.filePath()));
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

Result<> World::readFromFS(const QFileInfo& file)
{
    const auto bytes = getLevelDatDataFromFS(file);
    if (!bytes)
    {
        return Unexpected(bytes.error());
    }
    if (bytes.value().isEmpty())
    {
        return Unexpected(u"level.dat is empty in %1."_s.arg(file.filePath()));
    }
    const QString level_dat_path = getLevelDatFromFS(file);
    levelDatTime = level_dat_path.isEmpty()
                       ? file.lastModified()
                       : QFileInfo(level_dat_path).lastModified();
    return loadFromLevelDat(bytes.value());
}

Result<> World::readFromZip(const QFileInfo& file)
{
    Archive::Reader reader;
    if (auto open_res =
            reader.open(file.absoluteFilePath(), Archive::ReadMode::ZipOnly);
        !open_res)
    {
        return open_res;
    }

    int best_depth = std::numeric_limits<int>::max();
    QString best_location;
    QByteArray best_data;
    QDateTime best_time;

    Archive::EntryInfo info;
    while (true)
    {
        auto next_res = reader.nextEntry(info);
        if (!next_res)
        {
            return Unexpected(std::move(next_res).error());
        }
        if (!next_res.value())
        {
            break;
        }
        if (info.m_is_directory || info.m_is_symlink || info.m_is_hardlink)
        {
            if (auto skip_res = reader.skipEntry(); !skip_res)
            {
                return skip_res;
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
        if (auto skip_res = reader.skipEntry(); !skip_res)
        {
            return skip_res;
        }
    }

    if (best_depth == std::numeric_limits<int>::max())
    {
        return Unexpected(
            u"Archive %1 does not contain a level.dat file."_s.arg(
                file.fileName()));
    }

    m_containerOffsetPath = best_location;
    levelDatTime = best_time;
    return loadFromLevelDat(best_data);
}

Result<> World::install(const QString& to, const QString& name)
{
    const QString final_path =
        FS::pathCombine(to, FS::dirNameFromString(m_actualName, to));
    if (!FS::ensureFolderPathExists(final_path))
    {
        return Unexpected(
            QCoreApplication::translate("World",
                                        "Failed to create world directory %1.")
                .arg(final_path));
    }
    if (m_containerFile.isFile())
    {
        if (auto extract_res = MMCZip::extractDir(
                m_containerFile.absoluteFilePath(), m_containerOffsetPath,
                final_path);
            !extract_res)
        {
            return Unexpected(std::move(extract_res).error());
        }
    }
    else if (m_containerFile.isDir())
    {
        const QString from = m_containerFile.filePath();
        if (!FS::copy(from, final_path).run())
        {
            return Unexpected(
                QCoreApplication::translate(
                    "World", "Failed to copy world from %1 to %2.")
                    .arg(from, final_path));
        }
    }
    else
    {
        return Unexpected(QCoreApplication::translate(
            "World", "World container is neither a file nor a folder."));
    }

    if (!name.isEmpty() && m_actualName != name)
    {
        auto new_world = World::fromPath(QFileInfo(final_path));
        if (!new_world)
        {
            return Unexpected(std::move(new_world).error());
        }
        return new_world.value().rename(name);
    }
    return {};
}

Result<> World::rename(const QString& to)
{
    if (m_containerFile.isFile())
    {
        return Unexpected(QCoreApplication::translate(
            "World", "Cannot rename a zipped world in place."));
    }

    auto raw_data = getLevelDatDataFromFS(m_containerFile);
    if (!raw_data)
    {
        return Unexpected(std::move(raw_data).error());
    }

    auto world_data = parseLevelDat(raw_data.value());
    if (!world_data)
    {
        return Unexpected(std::move(world_data).error());
    }
    NBT::Tag* data_tag = world_data.value().find("Data", NBT::TagType::Compound);
    if (!data_tag || !data_tag->asCompound())
    {
        return Unexpected(QCoreApplication::translate(
            "World", "level.dat is missing its Data compound."));
    }
    data_tag->asCompound()->set("LevelName", NBT::Tag::makeString(to));
    auto serialized = serializeLevelDat(world_data.value());
    if (!serialized)
    {
        return Unexpected(
            QCoreApplication::translate("World",
                                        "Unable to serialize level.dat: %1")
                .arg(serialized.error()));
    }

    if (auto write_res =
            putLevelDatDataToFS(m_containerFile, serialized.value());
        !write_res)
    {
        return write_res;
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
            return Unexpected(
                QCoreApplication::translate(
                    "World", "Failed to rename world directory %1 to %2: %3")
                    .arg(m_containerFile.absoluteFilePath(), new_path,
                         container.errorString()));
        }
        m_containerFile = QFileInfo(new_path);
        m_folderName = m_containerFile.fileName();
        const QFileInfo assumed_icon_path(m_containerFile.absoluteFilePath() +
                                          u"/icon.png"_s);
        m_iconFile = assumed_icon_path.exists()
                         ? assumed_icon_path.absoluteFilePath()
                         : QString();
    }

    return {};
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

Result<> World::loadFromLevelDat(const QByteArray& data)
{
    const auto level_data = parseLevelDat(data);
    if (!level_data)
    {
        return Unexpected(level_data.error());
    }

    const NBT::Tag* value_ptr =
        level_data.value().find("Data", NBT::TagType::Compound);
    const NBT::Compound* compound =
        value_ptr ? value_ptr->asCompound() : nullptr;
    if (!compound)
    {
        return Unexpected(
            u"Unable to read NBT Data compound from %1."_s.arg(m_folderName));
    }

    const auto name = readString(*compound, "LevelName");
    m_actualName = name ? *name : m_folderName;

    const auto timestamp = readLong(*compound, "LastPlayed");
    m_lastPlayed =
        timestamp ? QDateTime::fromMSecsSinceEpoch(*timestamp) : levelDatTime;

    m_gameType = readGameType(*compound, "GameType");

    optional<int64_t> random_seed;
    const NBT::Tag* world_gen_value =
        compound->find("WorldGenSettings", NBT::TagType::Compound);
    if (const NBT::Compound* world_gen =
            world_gen_value ? world_gen_value->asCompound() : nullptr)
    {
        random_seed = readLong(*world_gen, "seed");
    }
    if (!random_seed)
    {
        random_seed = readLong(*compound, "RandomSeed");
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
    return {};
}

Result<> World::destroy()
{
    if (m_containerFile.isDir() || m_containerFile.isFile() ||
        m_containerFile.isSymLink() || m_containerFile.isJunction())
    {
        if (!FS::deletePath(m_containerFile.absoluteFilePath()))
        {
            return Unexpected(u"Failed to delete world at %1."_s.arg(
                m_containerFile.absoluteFilePath()));
        }
    }
    return {};
}

bool World::operator==(const World& other) const
{
    return folderName() == other.folderName();
}
