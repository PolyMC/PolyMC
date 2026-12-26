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

#include "GZip.h"
#include <MMCZip.h>
#include <FileSystem.h>
#include <sstream>
#include <io/stream_reader.h>
#include <io/stream_writer.h>
#include <tag_compound.h>
#include <tag_string.h>
#include <tag_primitive.h>
#include <value.h>
#include <value_initializer.h>
#include <quazip/quazip.h>
#include <quazip/quazipfile.h>
#include <quazip/quazipfileinfo.h>

#include <QCoreApplication>

#include <exception>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <typeinfo>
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

std::unique_ptr<nbt::tag_compound> parseLevelDat(const QByteArray& data)
{
    QByteArray output;
    if (!GZip::unzip(data, output))
    {
        return nullptr;
    }
    std::istringstream stream(std::string(output.constData(), output.size()));
    try
    {
        auto pair = nbt::io::read_compound(stream);

        if (pair.first != "")
        {
            return nullptr;
        }

        return std::move(pair.second);
    }
    catch (const nbt::io::input_error& e)
    {
        qCWarning(lcMinecraft) << "Unable to parse level.dat:" << e.what();
        return nullptr;
    }
    // Anything else, like running out of memory on a broken file, would
    // otherwise take the launcher down with it
    catch (const std::exception& e)
    {
        qCWarning(lcMinecraft) << "Unable to parse level.dat:" << e.what();
        return nullptr;
    }
}

QByteArray serializeLevelDat(const nbt::tag_compound* level)
{
    std::ostringstream stream;
    nbt::io::write_tag("", *level, stream);
    const std::string serialized = stream.str();
    return QByteArray(serialized.data(),
                      static_cast<qsizetype>(serialized.size()));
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
    QuaZip zip(file.absoluteFilePath());
    is_valid = zip.open(QuaZip::mdUnzip);
    if (!is_valid)
    {
        return;
    }
    auto [location, _] = MMCZip::findFolderOfFileInZip(&zip, {u"level.dat"_s});
    is_valid = !location.isEmpty();
    if (!is_valid)
    {
        return;
    }
    m_containerOffsetPath = location;
    QuaZipFile zipped_file(&zip);
    // read the install profile
    is_valid = zip.setCurrentFile(location + u"level.dat"_s);
    if (!is_valid)
    {
        return;
    }
    is_valid = zipped_file.open(QIODevice::ReadOnly);
    QuaZipFileInfo64 level_dat_info;
    zipped_file.getFileInfo(&level_dat_info);
    auto modified_time = level_dat_info.getNTFSmTime();
    if (!modified_time.isValid())
    {
        modified_time = level_dat_info.dateTime;
    }
    levelDatTime = modified_time;
    if (!is_valid)
    {
        return;
    }
    loadFromLevelDat(zipped_file.readAll());
    zipped_file.close();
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
        QuaZip zip(m_containerFile.absoluteFilePath());
        if (!zip.open(QuaZip::mdUnzip))
        {
            return false;
        }
        ok = MMCZip::extractSubDir(&zip, m_containerOffsetPath, final_path)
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

    const auto world_data = parseLevelDat(data);
    if (!world_data)
    {
        return false;
    }
    // at() throws when there is no such key
    if (!world_data->has_key("Data", nbt::tag_type::Compound))
    {
        return false;
    }
    auto& value = world_data->at("Data");
    auto& data_compound = value.as<nbt::tag_compound>();
    data_compound.put("LevelName",
                      nbt::value_initializer(to.toUtf8().data()));
    try
    {
        data = serializeLevelDat(world_data.get());
    }
    catch (const std::exception& e)
    {
        qCWarning(lcMinecraft) << "Unable to write level.dat:" << e.what();
        return false;
    }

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

optional<QString> read_string(const nbt::value& parent, const char* name)
{
    try
    {
        const auto& named_value = parent.at(name);
        if (named_value.get_type() != nbt::tag_type::String)
        {
            return nullopt;
        }
        const auto& tag_string = named_value.as<nbt::tag_string>();
        return QString::fromStdString(tag_string.get());
    }
    catch (const std::out_of_range&)
    {
        // fallback for old world formats
        qCWarning(lcMinecraft) << "String NBT tag" << name << "could not be found.";
        return nullopt;
    }
    catch (const std::bad_cast&)
    {
        // type mismatch
        qCWarning(lcMinecraft) << "NBT tag" << name << "could not be converted to string.";
        return nullopt;
    }
}

optional<int64_t> read_long(const nbt::value& parent, const char* name)
{
    try
    {
        const auto& named_value = parent.at(name);
        if (named_value.get_type() != nbt::tag_type::Long)
        {
            return nullopt;
        }
        const auto& tag_long = named_value.as<nbt::tag_long>();
        return tag_long.get();
    }
    catch (const std::out_of_range&)
    {
        // fallback for old world formats
        qCWarning(lcMinecraft) << "Long NBT tag" << name << "could not be found.";
        return nullopt;
    }
    catch (const std::bad_cast&)
    {
        // type mismatch
        qCWarning(lcMinecraft) << "NBT tag" << name << "could not be converted to long.";
        return nullopt;
    }
}

optional<int> read_int(const nbt::value& parent, const char* name)
{
    try
    {
        const auto& named_value = parent.at(name);
        if (named_value.get_type() != nbt::tag_type::Int)
        {
            return nullopt;
        }
        const auto& tag_int = named_value.as<nbt::tag_int>();
        return tag_int.get();
    }
    catch (const std::out_of_range&)
    {
        // fallback for old world formats
        qCWarning(lcMinecraft) << "Int NBT tag" << name << "could not be found.";
        return nullopt;
    }
    catch (const std::bad_cast&)
    {
        // type mismatch
        qCWarning(lcMinecraft) << "NBT tag" << name << "could not be converted to int.";
        return nullopt;
    }
}

GameType read_gametype(const nbt::value& parent, const char* name)
{
    return GameType(read_int(parent, name));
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

    const nbt::value* value_ptr = nullptr;
    try
    {
        value_ptr = &level_data->at("Data");
    }
    catch (const std::out_of_range& e)
    {
        qCWarning(lcMinecraft) << "Unable to read NBT tags from " << m_folderName << ":"
                   << e.what();
        is_valid = false;
        return;
    }
    const nbt::value& value = *value_ptr;

    is_valid = value.get_type() == nbt::tag_type::Compound;
    if (!is_valid)
    {
        return;
    }

    const auto name = read_string(value, "LevelName");
    m_actualName = name ? *name : m_folderName;

    const auto timestamp = read_long(value, "LastPlayed");
    m_lastPlayed =
        timestamp ? QDateTime::fromMSecsSinceEpoch(*timestamp) : levelDatTime;

    m_gameType = read_gametype(value, "GameType");

    optional<int64_t> random_seed;
    try
    {
        const auto& world_gen_value = value.at("WorldGenSettings");
        random_seed = read_long(world_gen_value, "seed");
    }
    catch (const std::out_of_range&)
    {
    }
    if (!random_seed)
    {
        random_seed = read_long(value, "RandomSeed");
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
