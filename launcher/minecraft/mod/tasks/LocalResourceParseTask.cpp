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

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QStringList>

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

void processMCMeta(Result& out, QByteArray&& data)
{
    const auto json_document = QJsonDocument::fromJson(data);
    auto pack_res = Json::requireObject(json_document.object(), "pack", {});
    if (!pack_res)
    {
        qCWarning(lcModParse)
            << "Failed to parse pack.mcmeta:" << pack_res.error();
        return;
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
}

void processPackTXT(Result& out, QByteArray&& data)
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

void processPackPNG(Result& out, const QByteArray& data)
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

bool readFileBytes(const QString& path, QByteArray& out)
{
    const QFileInfo info(path);
    if (!info.isFile())
    {
        return false;
    }
    QFile file(info.filePath());
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    out = file.readAll();
    return true;
}

void processPackFolder(ResourcePack::Kind kind, const QFileInfo& info,
                       Result& out)
{
    QByteArray data;
    if (kind == ResourcePack::Kind::Texture)
    {
        static const QStringList candidates = {
            u"pack.txt"_s, u"pack.json"_s, u"manifest.json"_s,
            u"manifest.json.txt"_s};
        for (const QString& candidate : candidates)
        {
            if (readFileBytes(FS::pathCombine(info.filePath(), candidate),
                              data) &&
                !data.isEmpty())
            {
                processPackTXT(out, std::move(data));
                break;
            }
        }
    }
    else if (readFileBytes(FS::pathCombine(info.filePath(), u"pack.mcmeta"_s),
                           data))
    {
        processMCMeta(out, std::move(data));
    }

    if (kind != ResourcePack::Kind::Data &&
        readFileBytes(FS::pathCombine(info.filePath(), u"pack.png"_s), data))
    {
        processPackPNG(out, data);
    }
}

void processPackZIP(ResourcePack::Kind kind, const QFileInfo& info, Result& out)
{
    if (kind == ResourcePack::Kind::Texture)
    {
        static const QByteArray candidates[] = {
            "pack.txt", "pack.json", "manifest.json", "manifest.json.txt"};
        auto files_res = MMCZip::readFiles(
            info.filePath(), {"pack.txt", "pack.json", "manifest.json",
                              "manifest.json.txt", "pack.png"});
        if (!files_res)
        {
            return;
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
        return;
    }

    auto files_res =
        kind == ResourcePack::Kind::Data
            ? MMCZip::readFiles(info.filePath(), {"pack.mcmeta"})
            : MMCZip::readFiles(info.filePath(), {"pack.mcmeta", "pack.png"});
    if (!files_res)
    {
        return;
    }
    auto files = std::move(files_res).value();
    if (auto it = files.find("pack.mcmeta"); it != files.end())
    {
        processMCMeta(out, std::move(it.value()));
    }
    if (auto it = files.find("pack.png"); it != files.end())
    {
        processPackPNG(out, it.value());
    }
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

bool process(ResourcePack::Kind kind, ResourceType type, const QFileInfo& info,
             Result& out)
{
    switch (type)
    {
        case ResourceType::FOLDER:
            processPackFolder(kind, info, out);
            break;
        case ResourceType::ZIPFILE:
            processPackZIP(kind, info, out);
            break;
        default:
            qCWarning(lcModParse) << "Invalid type for pack parse task!";
            return false;
    }
    return kind == ResourcePack::Kind::Data ? out.has_pack_format : true;
}

bool process(ResourcePack& pack)
{
    Result result;
    const bool ok = process(pack.kind(), pack.type(), pack.fileinfo(), result);
    if (ok)
    {
        applyResult(pack, std::move(result));
    }
    return ok;
}

bool processZIP(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::ZIPFILE);
    Result result;
    processPackZIP(pack.kind(), pack.fileinfo(), result);
    const bool ok =
        pack.kind() == ResourcePack::Kind::Data ? result.has_pack_format : true;
    if (ok)
    {
        applyResult(pack, std::move(result));
    }
    return ok;
}

bool processFolder(ResourcePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::FOLDER);
    Result result;
    processPackFolder(pack.kind(), pack.fileinfo(), result);
    const bool ok =
        pack.kind() == ResourcePack::Kind::Data ? result.has_pack_format : true;
    if (ok)
    {
        applyResult(pack, std::move(result));
    }
    return ok;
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

    bool ok = true;
    switch (m_mode)
    {
        case Mode::Mod:
            m_result = ModParse::parse(m_type, m_file_info);
            break;
        case Mode::ResourcePack:
        {
            ResourcePackUtils::Result pack_result;
            ok = ResourcePackUtils::process(ResourcePack::Kind::Resource,
                                            m_type, m_file_info, pack_result);
            m_result = std::move(pack_result);
            break;
        }
        case Mode::TexturePack:
        {
            ResourcePackUtils::Result pack_result;
            ok = ResourcePackUtils::process(ResourcePack::Kind::Texture, m_type,
                                            m_file_info, pack_result);
            m_result = std::move(pack_result);
            break;
        }
    }

    if (!ok)
    {
        emitFailed();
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
            ResourcePackUtils::applyResult(
                static_cast<ResourcePack&>(resource),
                std::move(std::get<ResourcePackUtils::Result>(m_result)));
            return;
    }
}

#include "moc_LocalResourceParseTask.cpp"
