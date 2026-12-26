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
 */

#include "LocalTexturePackParseTask.h"
#include "Logging.h"

#include "FileSystem.h"
#include "MMCZip.h"

#include <quazip/quazip.h>

#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <utility>

using namespace Qt::StringLiterals;

namespace TexturePackUtils
{

void applyResult(TexturePack& pack, Result&& result)
{
    if (result.has_description)
    {
        pack.setDescription(std::move(result.description));
    }
    if (!result.image.isNull())
    {
        pack.setImage(std::move(result.image));
    }
}

bool process(ResourceType type, const QFileInfo& file_info, Result& out)
{
    switch (type)
    {
        case ResourceType::FOLDER:
            TexturePackUtils::processFolder(file_info, out);
            return true;
        case ResourceType::ZIPFILE:
            TexturePackUtils::processZIP(file_info, out);
            return true;
        default:
            qCWarning(lcModParse) << "Invalid type for resource pack parse task!";
            return false;
    }
}

bool process(TexturePack& pack)
{
    Result result;
    if (!process(pack.type(), pack.fileinfo(), result))
    {
        return false;
    }
    applyResult(pack, std::move(result));
    return true;
}

void processFolder(const QFileInfo& file_info, Result& out)
{
    // some old texture packs might use other schemas, so fallback to those
    static const QStringList candidates = {
        u"pack.txt"_s, u"pack.json"_s, u"manifest.json"_s, u"manifest.json.txt"_s};

    for (const QString& c : candidates)
    {
        QFileInfo mcmeta_file_info(FS::pathCombine(file_info.filePath(), c));
        if (!mcmeta_file_info.isFile())
        {
            continue;
        }

        QFile mcmeta_file(mcmeta_file_info.filePath());

        if (!mcmeta_file.open(QIODevice::ReadOnly))
        {
            return;
        }

        auto data = mcmeta_file.readAll();
        mcmeta_file.close();
        if (data.isEmpty())
        {
            continue;
        }

        TexturePackUtils::processPackTXT(out, std::move(data));
        break;
    }

    QFileInfo image_file_info(
        FS::pathCombine(file_info.filePath(), u"pack.png"_s));
    if (image_file_info.isFile())
    {
        QFile image_file(image_file_info.filePath());
        if (!image_file.open(QIODevice::ReadOnly))
        {
            return;
        }

        auto data = image_file.readAll();

        TexturePackUtils::processPackPNG(out, std::move(data));

        image_file.close();
    }
}

void processFolder(TexturePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::FOLDER);

    Result result;
    processFolder(pack.fileinfo(), result);
    applyResult(pack, std::move(result));
}

void processZIP(const QFileInfo& file_info, Result& out)
{
    QuaZip zip(file_info.filePath());
    if (!zip.open(QuaZip::mdUnzip))
    {
        return;
    }

    // some old texture packs might use other schemas, so fallback to those
    static const QByteArray candidates[] = {
        "pack.txt", "pack.json", "manifest.json", "manifest.json.txt"};

    auto files = MMCZip::readFiles(
        &zip, {"pack.txt", "pack.json", "manifest.json", "manifest.json.txt",
               "pack.png"});

    for (const QByteArray& c : candidates)
    {
        auto it = files.find(c);
        if (it == files.end() || it.value().isEmpty())
        {
            continue;
        }

        TexturePackUtils::processPackTXT(out, std::move(it.value()));
        break;
    }

    if (auto it = files.find("pack.png"); it != files.end())
    {
        TexturePackUtils::processPackPNG(out, std::move(it.value()));
    }

    zip.close();
}

void processZIP(TexturePack& pack)
{
    Q_ASSERT(pack.type() == ResourceType::ZIPFILE);

    Result result;
    processZIP(pack.fileinfo(), result);
    applyResult(pack, std::move(result));
}

void processPackTXT(Result& out, QByteArray&& raw_data)
{
    // some packs may have a JSON pack.txt, or none at all
    // in this case fall back to manifest.json parsing
    QJsonParseError err;
    auto doc = QJsonDocument::fromJson(raw_data, &err);
    if (err.error == QJsonParseError::NoError && doc.isObject())
    {
        auto obj = doc.object().value(u"description"_s).isObject()
                       ? doc.object().value(u"description"_s).toObject()
                       : doc.object();
        QStringList parts = {obj.value(u"name"_s).toString(),
                             obj.value(u"line1"_s).toString(),
                             obj.value(u"line2"_s).toString()};
        parts.removeAll({});
        if (!parts.isEmpty())
        {
            out.description = parts.join(u'\n');
            out.has_description = true;
            return;
        }
    }

    out.description = QString::fromUtf8(raw_data).trimmed();
    out.has_description = true;
}

void processPackTXT(TexturePack& pack, QByteArray&& raw_data)
{
    Result result;
    processPackTXT(result, std::move(raw_data));
    applyResult(pack, std::move(result));
}

void processPackPNG(Result& out, QByteArray&& raw_data)
{
    auto img = QImage::fromData(raw_data);
    if (!img.isNull())
    {
        constexpr QSize max_size(128, 128);
        if (img.width() > max_size.width() || img.height() > max_size.height())
        {
            img = img.scaled(max_size, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
        }
        out.image = std::move(img);
    }
    else
    {
        qCWarning(lcModParse) << "Failed to parse pack.png.";
    }
}

void processPackPNG(TexturePack& pack, QByteArray&& raw_data)
{
    Result result;
    processPackPNG(result, std::move(raw_data));
    applyResult(pack, std::move(result));
}
}  // namespace TexturePackUtils

LocalTexturePackParseTask::LocalTexturePackParseTask(
    int token, ResourceType type, const QFileInfo& file_info)
    : Task(nullptr),
      m_token(token),
      m_type(type),
      m_file_info(file_info)
{
}

bool LocalTexturePackParseTask::abort()
{
    m_aborted = true;
    return true;
}

void LocalTexturePackParseTask::executeTask()
{
    if (!TexturePackUtils::process(m_type, m_file_info, m_result))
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

#include "moc_LocalTexturePackParseTask.cpp"
