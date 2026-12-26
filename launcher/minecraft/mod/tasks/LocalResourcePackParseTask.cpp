// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include "LocalResourcePackParseTask.h"
#include "Logging.h"

#include "FileSystem.h"
#include "Json.h"
#include "MMCZip.h"

#include <quazip/quazip.h>

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QString>

#include <utility>

using namespace Qt::StringLiterals;

namespace ResourcePackUtils
{

void applyResult(ResourcePack& pack, Result&& result)
{
    if (result.has_description)
    {
        pack.setDescription(std::move(result.description));
    }
    if (result.has_pack_format)
    {
        pack.setPackFormat(result.pack_format, result.min_format,
                           result.max_format);
    }
    if (!result.image.isNull())
    {
        pack.setImage(std::move(result.image));
    }
}

bool process(ResourceType type, const QFileInfo& info, Result& out)
{
    switch (type)
    {
        case ResourceType::FOLDER:
            ResourcePackUtils::processFolder(info, out);
            return true;
        case ResourceType::ZIPFILE:
            ResourcePackUtils::processZIP(info, out);
            return true;
        default:
            qCWarning(lcModParse) << "Invalid type for resource pack parse task!";
            return false;
    }
}

bool process(ResourcePack& pack)
{
    Result result;
    if (!process(pack.type(), pack.fileinfo(), result))
    {
        return false;
    }
    applyResult(pack, std::move(result));
    return true;
}

void processFolder(const QFileInfo& info, Result& out)
{
    const QFileInfo mcmeta_file_info(
        FS::pathCombine(info.filePath(), u"pack.mcmeta"_s));
    if (mcmeta_file_info.isFile())
    {
        QFile mcmeta_file(mcmeta_file_info.filePath());
        if (!mcmeta_file.open(QIODevice::ReadOnly))
        {
            return;
        }

        auto data = mcmeta_file.readAll();

        ResourcePackUtils::processMCMeta(out, std::move(data));

        mcmeta_file.close();
    }

    const QFileInfo image_file_info(
        FS::pathCombine(info.filePath(), u"pack.png"_s));
    if (image_file_info.isFile())
    {
        QFile image_file(image_file_info.filePath());
        if (!image_file.open(QIODevice::ReadOnly))
        {
            return;
        }

        auto data = image_file.readAll();

        ResourcePackUtils::processPackPNG(out, std::move(data));

        image_file.close();
    }
}

void processFolder(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::FOLDER);

    Result result;
    processFolder(pack.fileinfo(), result);
    applyResult(pack, std::move(result));
}

void processZIP(const QFileInfo& info, Result& out)
{
    QuaZip zip(info.filePath());
    if (!zip.open(QuaZip::mdUnzip))
    {
        return;
    }

    auto files = MMCZip::readFiles(&zip, {"pack.mcmeta", "pack.png"});
    if (auto it = files.find("pack.mcmeta"); it != files.end())
    {
        ResourcePackUtils::processMCMeta(out, std::move(it.value()));
    }

    if (auto it = files.find("pack.png"); it != files.end())
    {
        ResourcePackUtils::processPackPNG(out, std::move(it.value()));
    }

    zip.close();
}

void processZIP(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::ZIPFILE);

    Result result;
    processZIP(pack.fileinfo(), result);
    applyResult(pack, std::move(result));
}

// this is either a single major version, or [major, minor]
static std::pair<int, int> parsePackFormatVersion(const QJsonValue& value)
{
    if (value.isDouble())
    {
        return {value.toInt(), 0};
    }

    std::pair<int, int> version;
    if (value.isArray())
    {
        const auto array = value.toArray();
        if (array.size() >= 1)
        {
            version.first = array.at(0).toInt();
        }
        if (array.size() >= 2)
        {
            version.second = array.at(1).toInt();
        }
    }
    return version;
}

static QString parsePackDescription(const QJsonValue& value)
{
    if (value.isString())
    {
        return value.toString();
    }

    if (value.isObject())
    {
        return Json::ensureString(value.toObject().value(u"fallback"_s), u""_s);
    }

    return u""_s;
}

// https://minecraft.wiki/w/Tutorials/Creating_a_resource_pack#Formatting_pack.mcmeta
void processMCMeta(Result& out, QByteArray&& data)
{
    try
    {
        const auto json_document = QJsonDocument::fromJson(data);
        const auto pack_object =
            Json::requireObject(json_document.object(), "pack", {});

        out.description =
            parsePackDescription(pack_object.value(u"description"_s));
        out.has_description = true;

        int pack_format = 0;
        std::pair<int, int> min_format;
        std::pair<int, int> max_format;
        if (pack_object.contains(u"pack_format"_s))
        {
            pack_format = Json::ensureInteger(pack_object, "pack_format", 0);
        }
        if (pack_object.contains(u"min_format"_s))
        {
            min_format =
                parsePackFormatVersion(pack_object.value(u"min_format"_s));
        }
        if (pack_object.contains(u"max_format"_s))
        {
            max_format =
                parsePackFormatVersion(pack_object.value(u"max_format"_s));
        }

        out.pack_format = pack_format;
        out.min_format = min_format;
        out.max_format = max_format;
        out.has_pack_format = true;
    }
    catch (const Json::JsonException& error)
    {
        qCWarning(lcModParse)
            << "JsonException: " << error.what() << error.cause();
    }
}

void processMCMeta(ResourcePack& pack, QByteArray&& data)
{
    Result result;
    processMCMeta(result, std::move(data));
    applyResult(pack, std::move(result));
}

void processPackPNG(Result& out, QByteArray&& data)
{
    auto image = QImage::fromData(data);
    if (!image.isNull())
    {
        constexpr QSize max_size(128, 128);
        if (image.width() > max_size.width() ||
            image.height() > max_size.height())
        {
            image = image.scaled(max_size, Qt::KeepAspectRatio,
                                 Qt::SmoothTransformation);
        }
        out.image = std::move(image);
    }
    else
    {
        qCWarning(lcModParse) << "Failed to parse pack.png.";
    }
}

void processPackPNG(ResourcePack& pack, QByteArray&& data)
{
    Result result;
    processPackPNG(result, std::move(data));
    applyResult(pack, std::move(result));
}
}  // namespace ResourcePackUtils

LocalResourcePackParseTask::LocalResourcePackParseTask(
    int token, ResourceType type, const QFileInfo& info)
    : Task(nullptr),
      m_token(token),
      m_type(type),
      m_file_info(info)
{
}

bool LocalResourcePackParseTask::abort()
{
    m_aborted = true;
    return true;
}

void LocalResourcePackParseTask::executeTask()
{
    if (!ResourcePackUtils::process(m_type, m_file_info, m_result))
    {
        emitFailed();
        return;
    }

    if (m_aborted)
    {
        emitAborted();
    }
    else
    {
        emitSucceeded();
    }
}

#include "moc_LocalResourcePackParseTask.cpp"
