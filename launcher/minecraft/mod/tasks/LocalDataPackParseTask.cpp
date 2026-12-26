// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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

#include "LocalDataPackParseTask.h"
#include "Logging.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include "FileSystem.h"
#include "Json.h"
#include "MMCZip.h"
#include "minecraft/mod/ResourcePack.h"

using namespace Qt::StringLiterals;

namespace DataPackUtils
{

namespace
{

QString buildStyle(const QJsonObject& obj)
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
    if (const QString style = buildStyle(obj); !style.isEmpty())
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

bool processMCMeta(DataPack* pack, QByteArray&& data)
{
    if (!pack)
    {
        return false;
    }
    ResourcePackUtils::Result result;
    ResourcePackUtils::processMCMeta(result, std::move(data));
    if (!result.has_pack_format)
    {
        return false;
    }
    ResourcePackUtils::applyResult(*pack, std::move(result));
    return true;
}

bool processFolder(DataPack* pack)
{
    if (!pack)
    {
        return false;
    }
    Q_ASSERT(pack->type() == ResourceType::FOLDER);

    const QFileInfo mcmeta_info(
        FS::pathCombine(pack->fileinfo().filePath(), u"pack.mcmeta"_s));
    if (!mcmeta_info.isFile())
    {
        return false;
    }
    QFile mcmeta_file(mcmeta_info.filePath());
    if (!mcmeta_file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    QByteArray data = mcmeta_file.readAll();
    mcmeta_file.close();
    return processMCMeta(pack, std::move(data));
}

bool processZIP(DataPack* pack)
{
    if (!pack)
    {
        return false;
    }
    Q_ASSERT(pack->type() == ResourceType::ZIPFILE);

    auto files_res = MMCZip::readFiles(pack->fileinfo().filePath(),
                                       {"pack.mcmeta"});
    if (!files_res)
    {
        return false;
    }
    auto files = std::move(files_res).value();
    auto it = files.find("pack.mcmeta");
    if (it == files.end())
    {
        return false;
    }
    return processMCMeta(pack, std::move(it.value()));
}

bool process(DataPack* pack)
{
    if (!pack)
    {
        return false;
    }
    switch (pack->type())
    {
        case ResourceType::FOLDER:
            return processFolder(pack);
        case ResourceType::ZIPFILE:
            return processZIP(pack);
        default:
            qCWarning(lcModParse) << "Invalid type for data pack parse task!";
            return false;
    }
}

bool validate(const QFileInfo& file)
{
    DataPack pack(file);
    return process(&pack) && pack.valid();
}

bool validateResourcePack(const QFileInfo& file)
{
    ResourcePack pack(file);
    return ResourcePackUtils::process(pack) && pack.valid();
}

}  // namespace DataPackUtils

LocalDataPackParseTask::LocalDataPackParseTask(int token, ResourceType type,
                                               const QFileInfo& info)
    : Task(nullptr), m_token(token), m_type(type), m_file_info(info)
{
}

bool LocalDataPackParseTask::abort()
{
    m_aborted.store(true);
    return true;
}

void LocalDataPackParseTask::executeTask()
{
    if (!ResourcePackUtils::process(m_type, m_file_info, m_result) ||
        !m_result.has_pack_format)
    {
        emitFailed(u"Failed to parse data pack"_s);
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

#include "moc_LocalDataPackParseTask.cpp"
