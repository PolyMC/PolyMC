// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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
 *      Prism Launcher - Minecraft Launcher
 *      Copyright (C) 2022 Rachel Powers <508861+Ryex@users.noreply.github.com>
 */

#include "LocalResourceParseTask.h"
#include "Logging.h"
#include "ModParse.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStringList>

#include <optional>
#include <utility>

#include "FileSystem.h"
#include "Json.h"
#include "MMCZip.h"
#include "minecraft/mod/Mod.h"

using namespace Qt::StringLiterals;

namespace ResourcePackUtils
{

namespace
{

QString buildComponentStyle(const QJsonObject& obj)
{
    QStringList styles;
    if (const QString color = obj.value("color"_L1).toString();
        !color.isEmpty())
    {
        styles << u"color: %1;"_s.arg(color);
    }
    if (obj.contains("bold"_L1))
    {
        const QString weight =
            obj.value("bold"_L1).toBool() ? u"bold"_s : u"normal"_s;
        styles << u"font-weight: %1;"_s.arg(weight);
    }
    if (obj.contains("italic"_L1))
    {
        const QString style =
            obj.value("italic"_L1).toBool() ? u"italic"_s : u"normal"_s;
        styles << u"font-style: %1;"_s.arg(style);
    }

    return styles.isEmpty() ? QString()
                            : u"style=\"%1\""_s.arg(styles.join(u' '));
}

QString processComponentArray(const QJsonArray& array, bool strikethrough,
                              bool underline)
{
    QString result;
    for (const QJsonValue& current : array)
    {
        result += processComponent(current, strikethrough, underline);
    }
    return result;
}

QString processComponentObject(const QJsonObject& obj, bool strikethrough,
                               bool underline)
{
    underline = obj.value("underlined"_L1).toBool(underline);
    strikethrough = obj.value("strikethrough"_L1).toBool(strikethrough);

    QString result = obj.value("text"_L1).toString();
    if (result.isEmpty() && obj.contains("fallback"_L1))
    {
        result = obj.value("fallback"_L1).toString();
    }
    if (underline)
    {
        result = u"<u>%1</u>"_s.arg(result);
    }
    if (strikethrough)
    {
        result = u"<s>%1</s>"_s.arg(result);
    }
    if (obj.contains("extra"_L1))
    {
        result += processComponentArray(obj.value("extra"_L1).toArray(),
                                        strikethrough, underline);
    }
    if (const QString style = buildComponentStyle(obj); !style.isEmpty())
    {
        result = u"<span %1>%2</span>"_s.arg(style, result);
    }
    if (obj.contains("clickEvent"_L1))
    {
        const QJsonObject click_event = obj.value("clickEvent"_L1).toObject();
        const QString action = click_event.value("action"_L1).toString();
        const QString link = click_event.value("value"_L1).toString();
        if (action == "open_url"_L1 && !link.isEmpty())
        {
            result = u"<a href=\"%1\">%2</a>"_s.arg(link, result);
        }
    }
    return result;
}

std::pair<int, int> parsePackFormatVersion(const QJsonValue& value)
{
    if (value.isDouble())
    {
        return {value.toInt(), 0};
    }

    std::pair<int, int> version = {0, 0};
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

[[nodiscard]] Result<> processMCMeta(PackData& out, QByteArray&& data)
{
    auto doc_res = Json::requireDocument(data, "pack.mcmeta"_L1);
    if (!doc_res)
    {
        qCWarning(lcModParse)
            << "Failed to parse pack.mcmeta:" << doc_res.error();
        return Unexpected(std::move(doc_res).error());
    }
    auto root_res = Json::requireObject(doc_res.value(), "pack.mcmeta"_L1);
    if (!root_res)
    {
        qCWarning(lcModParse)
            << "Failed to parse pack.mcmeta:" << root_res.error();
        return Unexpected(std::move(root_res).error());
    }
    auto pack_res = Json::requireObject(root_res.value(), "pack", {});
    if (!pack_res)
    {
        qCWarning(lcModParse)
            << "Failed to parse pack.mcmeta:" << pack_res.error();
        return Unexpected(std::move(pack_res).error());
    }
    const QJsonObject pack_object = std::move(pack_res).value();

    out.description = processComponent(pack_object.value("description"_L1));
    out.has_description = true;

    if (pack_object.contains("pack_format"_L1))
    {
        out.pack_format = Json::ensureInteger(pack_object, "pack_format", 0);
    }
    if (pack_object.contains("min_format"_L1))
    {
        out.min_format =
            parsePackFormatVersion(pack_object.value("min_format"_L1));
    }
    if (pack_object.contains("max_format"_L1))
    {
        out.max_format =
            parsePackFormatVersion(pack_object.value("max_format"_L1));
    }
    out.has_pack_format = true;
    return {};
}

void processPackTXT(PackData& out, QByteArray&& data)
{
    QJsonParseError parse_error;
    const auto json_document = QJsonDocument::fromJson(data, &parse_error);
    if (parse_error.error == QJsonParseError::NoError &&
        json_document.isObject())
    {
        const auto root_object = json_document.object();
        const auto description_value = root_object.value("description"_L1);
        const auto description_object = description_value.isObject()
                                            ? description_value.toObject()
                                            : root_object;
        QStringList parts = {description_object.value("name"_L1).toString(),
                             description_object.value("line1"_L1).toString(),
                             description_object.value("line2"_L1).toString()};
        parts.removeAll({});
        if (!parts.isEmpty())
        {
            out.description = parts.join(u'\n');
            out.has_description = true;
            return;
        }
    }

    out.description = QString::fromUtf8(data).trimmed();
    out.has_description = true;
}

void processPackPNG(PackData& out, const QByteArray& data)
{
    QImage image = QImage::fromData(data);
    if (image.isNull())
    {
        qCWarning(lcModParse) << "Failed to parse pack.png.";
        return;
    }
    constexpr QSize max_size(128, 128);
    if (image.width() > max_size.width() || image.height() > max_size.height())
    {
        image = image.scaled(max_size, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    out.image = std::move(image);
}

[[nodiscard]] Result<std::optional<QByteArray>> readOptionalFileBytes(
    const QString& path)
{
    const QFileInfo info(path);
    if (!info.isFile())
    {
        return std::optional<QByteArray>{};
    }
    auto data_res = FS::read(info.filePath());
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    return std::optional<QByteArray>(std::move(data_res).value());
}

[[nodiscard]] Result<PackData> processPackFolder(ResourcePack::Kind kind,
                                                 const QFileInfo& info)
{
    PackData out;
    if (kind == ResourcePack::Kind::Texture)
    {
        static const QStringList candidates = {
            u"pack.txt"_s, u"pack.json"_s, u"manifest.json"_s,
            u"manifest.json.txt"_s};
        for (const QString& candidate : candidates)
        {
            auto data_res = readOptionalFileBytes(
                FS::pathCombine(info.filePath(), candidate));
            if (!data_res)
            {
                return Unexpected(std::move(data_res).error());
            }
            if (data_res.value() && !data_res.value()->isEmpty())
            {
                processPackTXT(out, std::move(*data_res.value()));
                break;
            }
        }
    }
    else
    {
        auto data_res = readOptionalFileBytes(
            FS::pathCombine(info.filePath(), u"pack.mcmeta"_s));
        if (!data_res)
        {
            return Unexpected(std::move(data_res).error());
        }
        if (data_res.value())
        {
            if (auto meta_res = processMCMeta(out, std::move(*data_res.value()));
                !meta_res)
            {
                return Unexpected(std::move(meta_res).error());
            }
        }
    }

    if (kind != ResourcePack::Kind::Data)
    {
        auto png_res = readOptionalFileBytes(
            FS::pathCombine(info.filePath(), u"pack.png"_s));
        if (!png_res)
        {
            return Unexpected(std::move(png_res).error());
        }
        if (png_res.value())
        {
            processPackPNG(out, *png_res.value());
        }
    }

    if (kind == ResourcePack::Kind::Data && !out.has_pack_format)
    {
        return Unexpected(u"Data pack is missing a valid pack.mcmeta."_s);
    }
    return out;
}

[[nodiscard]] Result<PackData> processPackZIP(ResourcePack::Kind kind,
                                              const QFileInfo& info)
{
    PackData out;
    if (kind == ResourcePack::Kind::Texture)
    {
        static const QByteArray candidates[] = {
            "pack.txt", "pack.json", "manifest.json", "manifest.json.txt"};
        auto files_res = MMCZip::readFiles(
            info.filePath(), {"pack.txt", "pack.json", "manifest.json",
                              "manifest.json.txt", "pack.png"});
        if (!files_res)
        {
            return Unexpected(std::move(files_res).error());
        }
        auto files = std::move(files_res).value();
        for (const QByteArray& candidate : candidates)
        {
            if (auto it = files.find(candidate);
                it != files.end() && !it.value().isEmpty())
            {
                processPackTXT(out, std::move(it.value()));
                break;
            }
        }
        if (auto it = files.find("pack.png"); it != files.end())
        {
            processPackPNG(out, it.value());
        }
        return out;
    }

    auto files_res =
        kind == ResourcePack::Kind::Data
            ? MMCZip::readFiles(info.filePath(), {"pack.mcmeta"})
            : MMCZip::readFiles(info.filePath(), {"pack.mcmeta", "pack.png"});
    if (!files_res)
    {
        return Unexpected(std::move(files_res).error());
    }
    auto files = std::move(files_res).value();
    if (auto it = files.find("pack.mcmeta"); it != files.end())
    {
        if (auto meta_res = processMCMeta(out, std::move(it.value()));
            !meta_res)
        {
            return Unexpected(std::move(meta_res).error());
        }
    }
    if (auto it = files.find("pack.png"); it != files.end())
    {
        processPackPNG(out, it.value());
    }

    if (kind == ResourcePack::Kind::Data && !out.has_pack_format)
    {
        return Unexpected(u"Data pack is missing a valid pack.mcmeta."_s);
    }
    return out;
}

}  // namespace

QString processComponent(const QJsonValue& value, bool strikethrough,
                         bool underline)
{
    if (value.isString())
    {
        return value.toString();
    }
    if (value.isBool())
    {
        return value.toBool() ? u"true"_s : u"false"_s;
    }
    if (value.isDouble())
    {
        return QString::number(value.toDouble());
    }
    if (value.isArray())
    {
        return processComponentArray(value.toArray(), strikethrough, underline);
    }
    if (value.isObject())
    {
        return processComponentObject(value.toObject(), strikethrough,
                                      underline);
    }
    qCWarning(lcModParse) << "Invalid text component type in pack.mcmeta!";
    return {};
}

void applyPackData(ResourcePack& pack, PackData&& data)
{
    if (data.has_description)
    {
        pack.setDescription(std::move(data.description));
    }
    if (data.has_pack_format)
    {
        pack.setPackFormat(data.pack_format, data.min_format, data.max_format);
    }
    if (!data.image.isNull())
    {
        pack.setImage(std::move(data.image));
    }
}

Result<PackData> process(ResourcePack::Kind kind, ResourceType type,
                         const QFileInfo& info)
{
    switch (type)
    {
        case ResourceType::FOLDER:
            return processPackFolder(kind, info);
        case ResourceType::ZIPFILE:
            return processPackZIP(kind, info);
        default:
            qCWarning(lcModParse) << "Invalid type for pack parse task!";
            return Unexpected(u"Invalid type for pack parse task."_s);
    }
}

Result<> process(ResourcePack& pack)
{
    auto data_res = process(pack.kind(), pack.type(), pack.fileinfo());
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    applyPackData(pack, std::move(data_res).value());
    return {};
}

Result<> processZIP(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::ZIPFILE);
    auto data_res = processPackZIP(pack.kind(), pack.fileinfo());
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    applyPackData(pack, std::move(data_res).value());
    return {};
}

Result<> processFolder(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::FOLDER);
    auto data_res = processPackFolder(pack.kind(), pack.fileinfo());
    if (!data_res)
    {
        return Unexpected(std::move(data_res).error());
    }
    applyPackData(pack, std::move(data_res).value());
    return {};
}

}  // namespace ResourcePackUtils

LocalResourceParseTask::LocalResourceParseTask(Mode mode, ResourceType type,
                                               const QFileInfo& file)
    : Task(nullptr), m_mode(mode), m_type(type), m_file_info(file)
{
}

bool LocalResourceParseTask::abort()
{
    m_aborted.store(true);
    return true;
}

void LocalResourceParseTask::executeTask()
{
    if (m_aborted.load())
    {
        emitAborted();
        return;
    }

    Result<> parse_res;
    switch (m_mode)
    {
        case Mode::Mod:
            if (auto mod_res = ModParse::parse(m_type, m_file_info); mod_res)
            {
                m_result = std::move(mod_res).value();
            }
            else
            {
                parse_res = Unexpected(std::move(mod_res).error());
            }
            break;
        case Mode::ResourcePack:
            if (auto pack_res = ResourcePackUtils::process(
                    ResourcePack::Kind::Resource, m_type, m_file_info);
                pack_res)
            {
                m_result = std::move(pack_res).value();
            }
            else
            {
                parse_res = Unexpected(std::move(pack_res).error());
            }
            break;
        case Mode::TexturePack:
            if (auto pack_res = ResourcePackUtils::process(
                    ResourcePack::Kind::Texture, m_type, m_file_info);
                pack_res)
            {
                m_result = std::move(pack_res).value();
            }
            else
            {
                parse_res = Unexpected(std::move(pack_res).error());
            }
            break;
    }

    if (!parse_res)
    {
        emitFailed(parse_res.error());
        return;
    }

    if (m_aborted.load())
    {
        emitAborted();
    }
    else
    {
        emitSucceeded();
    }
}

void LocalResourceParseTask::applyTo(Resource& resource)
{
    switch (m_mode)
    {
        case Mode::Mod:
            static_cast<Mod&>(resource).finishResolvingWithDetails(
                std::move(std::get<ModDetails>(m_result)));
            return;
        case Mode::ResourcePack:
        case Mode::TexturePack:
            ResourcePackUtils::applyPackData(
                static_cast<ResourcePack&>(resource),
                std::move(std::get<ResourcePackUtils::PackData>(m_result)));
            return;
    }
}

#include "moc_LocalResourceParseTask.cpp"
