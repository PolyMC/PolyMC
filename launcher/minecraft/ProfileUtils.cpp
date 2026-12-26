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

#include "ProfileUtils.h"
#include "Logging.h"
#include "minecraft/VersionFilterData.h"
#include "minecraft/OneSixVersionFormat.h"
#include "minecraft/Library.h"
#include "FileSystem.h"
#include "ProblemProvider.h"
#include "Json.h"
#include "Result.h"
#include <QDebug>

#include <QFile>
#include <QJsonArray>
#include <QJsonParseError>
#include <QList>
#include <QObject>
#include <memory>
#include <utility>

using namespace Qt::StringLiterals;

namespace ProfileUtils
{

namespace
{
constexpr int g_current_order_file_version = 1;

VersionFilePtr createErrorVersionFile(const QString& id,
                                      const QString& /*filepath*/,
                                      const QString& error)
{
    auto error_file = std::make_shared<VersionFile>();
    error_file->uid = error_file->name = id;
    // error_file->filename = filepath;
    error_file->addProblem(ProblemSeverity::Error, error);
    return error_file;
}

VersionFilePtr guardedParseJson(const QJsonDocument& doc, const QString& id,
                                const QString& filepath, bool ordered)
{
    auto res =
        OneSixVersionFormat::versionFileFromJson(doc, filepath, ordered);
    if (!res)
    {
        return createErrorVersionFile(id, filepath, res.error());
    }
    return std::move(res).value();
}

[[nodiscard]] Result<> parseOverrideOrders(const QJsonDocument& doc,
                                           PatchOrder& order)
{
    auto obj = Json::requireObject(doc);
    if (!obj)
    {
        return Unexpected(std::move(obj).error());
    }
    // check order file version.
    auto version = Json::requireInteger(obj.value().value(u"version"_s));
    if (!version)
    {
        return Unexpected(std::move(version).error());
    }
    if (version.value() != g_current_order_file_version)
    {
        return Unexpected(QObject::tr("Invalid order file version, expected %1")
                              .arg(g_current_order_file_version));
    }
    auto order_res = Json::requireArray(obj.value().value(u"order"_s));
    if (!order_res)
    {
        return Unexpected(std::move(order_res).error());
    }
    const QJsonArray order_array = std::move(order_res).value();
    for (const auto item : order_array)
    {
        auto item_str = Json::requireString(item);
        if (!item_str)
        {
            return Unexpected(std::move(item_str).error());
        }
        order.append(std::move(item_str).value());
    }
    return {};
}

void filterLwjgl(QList<LibraryPtr>& libs)
{
    QList<LibraryPtr> filtered_libs;
    for (const auto& lib : std::as_const(libs))
    {
        if (!g_version_filter_data.lwjglWhitelist.contains(lib->artifactPrefix()))
        {
            filtered_libs.append(lib);
        }
    }
    libs = filtered_libs;
}
}  // namespace

bool readOverrideOrders(const QString& path, PatchOrder& order) noexcept
{
    QFile order_file(path);
    if (!order_file.exists())
    {
        qCWarning(lcMinecraft) << "Order file doesn't exist. Ignoring.";
        return false;
    }
    if (!order_file.open(QFile::ReadOnly))
    {
        qCCritical(lcMinecraft) << "Couldn't open" << order_file.fileName()
                    << " for reading:" << order_file.errorString();
        qCWarning(lcMinecraft) << "Ignoring overriden order";
        return false;
    }

    // and it's valid JSON
    QJsonParseError error;
    const QJsonDocument doc =
        QJsonDocument::fromJson(order_file.readAll(), &error);
    if (error.error != QJsonParseError::NoError)
    {
        qCCritical(lcMinecraft) << "Couldn't parse" << order_file.fileName() << ":"
                    << error.errorString();
        qCWarning(lcMinecraft) << "Ignoring overriden order";
        return false;
    }

    // and then read it and process it if all above is true.
    const auto res = parseOverrideOrders(doc, order);
    if (!res)
    {
        qCCritical(lcMinecraft) << "Couldn't parse" << order_file.fileName()
                    << ": bad file format";
        qCWarning(lcMinecraft) << "Ignoring overriden order";
        order.clear();
        return false;
    }
    return true;
}

VersionFilePtr parseJsonFile(const QFileInfo& info, bool ordered) noexcept
{
    QFile file(info.absoluteFilePath());
    if (!file.open(QFile::ReadOnly))
    {
        const QString error_message =
            QObject::tr("Unable to open the version file %1: %2.")
                .arg(info.fileName(), file.errorString());
        return createErrorVersionFile(info.completeBaseName(),
                                      info.absoluteFilePath(), error_message);
    }
    QJsonParseError error;
    const auto data = file.readAll();
    const QJsonDocument doc = QJsonDocument::fromJson(data, &error);
    file.close();
    if (error.error != QJsonParseError::NoError)
    {
        int line = 1;
        int column = 0;
        for (int i = 0; i < error.offset; i++)
        {
            if (data[i] == '\n')
            {
                line++;
                column = 0;
                continue;
            }
            column++;
        }
        const QString error_message =
            QObject::tr(
                "Unable to process the version file %1: %2 at line %3 column "
                "%4.")
                .arg(info.fileName(), error.errorString())
                .arg(line)
                .arg(column);
        return createErrorVersionFile(info.completeBaseName(),
                                      info.absoluteFilePath(), error_message);
    }
    return guardedParseJson(doc, info.completeBaseName(),
                            info.absoluteFilePath(), ordered);
}

bool saveJsonFile(const QJsonDocument& doc, const QString& filename) noexcept
{
    return FS::writeFile(filename, doc.toJson());
}

void removeLwjglFromPatch(VersionFilePtr patch) noexcept
{
    filterLwjgl(patch->libraries);
}
}  // namespace ProfileUtils
