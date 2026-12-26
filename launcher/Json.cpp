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

#include "Json.h"

#include <QJsonParseError>

#include "FileSystem.h"
#include <limits>

using namespace Qt::StringLiterals;

namespace Json
{
Result<> write(const QJsonDocument& doc, const QString& filename) noexcept
{
    return FS::write(filename, doc.toJson());
}
Result<> write(const QJsonObject& object, const QString& filename) noexcept
{
    return write(QJsonDocument(object), filename);
}
Result<> write(const QJsonArray& array, const QString& filename) noexcept
{
    return write(QJsonDocument(array), filename);
}

QByteArray toText(const QJsonObject& obj) noexcept
{
    return QJsonDocument(obj).toJson(QJsonDocument::Compact);
}
QByteArray toText(const QJsonArray& array) noexcept
{
    return QJsonDocument(array).toJson(QJsonDocument::Compact);
}

Result<QJsonDocument> requireDocument(const QByteArray& data,
                                      const QString& what) noexcept
{
    QJsonParseError error;
    QJsonDocument doc = QJsonDocument::fromJson(data, &error);
    if (error.error != QJsonParseError::NoError)
    {
        return std::unexpected<QString>(what + u": Error parsing JSON: "_s +
                                        error.errorString());
    }
    return doc;
}
Result<QJsonDocument> requireDocument(const QString& filename,
                                      const QString& what) noexcept
{
    const auto data = FS::read(filename);
    if (!data)
    {
        return std::unexpected(data.error());
    }
    return requireDocument(*data, what);
}
Result<QJsonObject> requireObject(const QJsonDocument& doc,
                                  const QString& what) noexcept
{
    if (!doc.isObject())
    {
        return std::unexpected<QString>(what + u" is not an object"_s);
    }
    return doc.object();
}
Result<QJsonArray> requireArray(const QJsonDocument& doc,
                                const QString& what) noexcept
{
    if (!doc.isArray())
    {
        return std::unexpected<QString>(what + u" is not an array"_s);
    }
    return doc.array();
}

void writeString(QJsonObject& to, const QString& key,
                 const QString& value) noexcept
{
    if (!value.isEmpty())
    {
        to.insert(key, value);
    }
}

void writeStringList(QJsonObject& to, const QString& key,
                     const QStringList& values) noexcept
{
    if (!values.isEmpty())
    {
        QJsonArray array;
        for (const auto& value : values)
        {
            array.append(value);
        }
        to.insert(key, array);
    }
}

namespace
{
const char* convert(const QJsonValue& value, QString& out)
{
    if (!value.isString())
    {
        return " is not a string";
    }
    out = value.toString();
    return nullptr;
}

const char* convert(const QJsonValue& value, bool& out)
{
    if (!value.isBool())
    {
        return " is not a bool";
    }
    out = value.toBool();
    return nullptr;
}

const char* convert(const QJsonValue& value, double& out)
{
    if (!value.isDouble())
    {
        return " is not a double";
    }
    out = value.toDouble();
    return nullptr;
}

const char* convert(const QJsonValue& value, int64_t& out)
{
    if (!value.isDouble())
    {
        return " is not an integer";
    }
    const qint64 parsed = value.toInteger(0);
    if (parsed == 0 && value.toInteger(1) == 1)
    {
        return " is not an integer";
    }
    out = parsed;
    return nullptr;
}

const char* convert(const QJsonValue& value, int& out)
{
    int64_t parsed = 0;
    const char* complaint = convert(value, parsed);
    if (complaint)
    {
        return complaint;
    }
    if (parsed < (std::numeric_limits<int>::min)() ||
        parsed > (std::numeric_limits<int>::max)())
    {
        return " is not an integer";
    }
    out = static_cast<int>(parsed);
    return nullptr;
}

const char* convert(const QJsonValue& value, QJsonObject& out)
{
    if (!value.isObject())
    {
        return " is not an object";
    }
    out = value.toObject();
    return nullptr;
}

const char* convert(const QJsonValue& value, QJsonArray& out)
{
    if (!value.isArray())
    {
        return " is not an array";
    }
    out = value.toArray();
    return nullptr;
}

const char* convert(const QJsonValue& value, QUrl& out)
{
    QString text;
    const char* complaint = convert(value, text);
    if (complaint)
    {
        return complaint;
    }
    if (text.isEmpty())
    {
        out = QUrl();
        return nullptr;
    }
    out = QUrl(text, QUrl::StrictMode);
    return out.isValid() ? nullptr : " is not a correctly formatted URL";
}

const char* convert(const QJsonValue& value, QVariant& out)
{
    if (value.isNull() || value.isUndefined())
    {
        return " is null or undefined";
    }
    out = value.toVariant();
    return nullptr;
}

QString named(const QString& what, const QString& key)
{
    return what.isEmpty() ? u'\'' + key + u'\'' : what;
}

template <typename T>
Result<T> require(const QJsonValue& value, const QString& what)
{
    T out{};
    const char* complaint = convert(value, out);
    if (complaint)
    {
        return std::unexpected<QString>(what + QString::fromLatin1(complaint));
    }
    return out;
}

template <typename T>
Result<T> require(const QJsonValue& value, const QString& key,
                  const QString& what)
{
    if (value.isUndefined())
    {
        const QString label = named(what, key);
        return std::unexpected<QString>(label + u"s parent does not contain "_s +
                                        label);
    }
    T out{};
    const char* complaint = convert(value, out);
    if (complaint)
    {
        return std::unexpected<QString>(named(what, key) +
                                        QString::fromLatin1(complaint));
    }
    return out;
}

template <typename T>
T ensure(const QJsonValue& value, const T& fallback)
{
    T out{};
    if (value.isUndefined() || value.isNull() || convert(value, out))
    {
        return fallback;
    }
    return out;
}
}  // namespace

#define JSON_HELPERFUNCTIONS(NAME, TYPE)                                       \
    Result<TYPE> require##NAME(const QJsonValue& value,                        \
                               const QString& what) noexcept                   \
    {                                                                          \
        return require<TYPE>(value,                                            \
                             what.isEmpty() ? QStringLiteral("Value") : what); \
    }                                                                          \
    Result<TYPE> require##NAME(const QJsonObject& parent, const QString& key,  \
                               const QString& what) noexcept                   \
    {                                                                          \
        return require<TYPE>(parent.value(key), key, what);                    \
    }                                                                          \
    Result<TYPE> require##NAME(const QJsonObject& parent, const char* key,     \
                               const QString& what) noexcept                   \
    {                                                                          \
        const QJsonValue value = parent.value(QLatin1StringView(key));         \
        TYPE out{};                                                            \
        if (value.isUndefined() || convert(value, out))                        \
        {                                                                      \
            return require<TYPE>(value, QString::fromLatin1(key), what);       \
        }                                                                      \
        return out;                                                            \
    }                                                                          \
    TYPE ensure##NAME(const QJsonValue& value, const TYPE& fallback) noexcept  \
    {                                                                          \
        return ensure<TYPE>(value, fallback);                                  \
    }                                                                          \
    TYPE ensure##NAME(const QJsonObject& parent, const QString& key,           \
                      const TYPE& fallback) noexcept                           \
    {                                                                          \
        return ensure<TYPE>(parent.value(key), fallback);                      \
    }                                                                          \
    TYPE ensure##NAME(const QJsonObject& parent, const char* key,              \
                      const TYPE& fallback) noexcept                           \
    {                                                                          \
        return ensure<TYPE>(parent.value(QLatin1StringView(key)), fallback);   \
    }

JSON_HELPERFUNCTIONS(Array, QJsonArray)
JSON_HELPERFUNCTIONS(Object, QJsonObject)
JSON_HELPERFUNCTIONS(String, QString)
JSON_HELPERFUNCTIONS(Boolean, bool)
JSON_HELPERFUNCTIONS(Double, double)
JSON_HELPERFUNCTIONS(Integer, int)
JSON_HELPERFUNCTIONS(Integer64, int64_t)
JSON_HELPERFUNCTIONS(Url, QUrl)
JSON_HELPERFUNCTIONS(Variant, QVariant)

#undef JSON_HELPERFUNCTIONS

}  // namespace Json
