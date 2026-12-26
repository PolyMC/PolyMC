/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QMap>
#include <QString>
#include <QStringView>
#include <QVariant>

// Sectionless INI parser (for instance config files)
class INIFile : public QMap<QString, QVariant>
{
public:
    explicit INIFile();

    bool loadFile(QByteArrayView data);
    bool loadFile(const QByteArray& data)
    {
        return loadFile(QByteArrayView(data));
    }
    bool loadFile(const QString& path);
    bool saveFile(const QString& path);

    QVariant get(const QString& key, const QVariant& def) const;
    void set(const QString& key, const QVariant& value);
    static QString unescape(QStringView text);
    static QString escape(QStringView text);
};
