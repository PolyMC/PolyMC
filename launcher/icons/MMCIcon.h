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
#include <QIcon>
#include <QString>

enum IconType : unsigned
{
    Builtin,
    FileBased,
    ICONS_TOTAL,
    ToBeDeleted
};

QByteArray sniffIconFormat(const QString& path);
QIcon loadIconFromFile(const QString& path, const QByteArray& format);

struct MMCImage
{
    mutable QIcon icon;
    QString key;
    QString filename;
    QByteArray m_format;
    qint64 m_last_modified = 0;
    mutable bool m_load_failed = false;

    bool present() const
    {
        return !icon.isNull() || !key.isEmpty() ||
               (!filename.isEmpty() && !m_load_failed);
    }
};

struct MMCIcon
{
    QString m_key;
    QString m_name;
    MMCImage m_images[ICONS_TOTAL];
    IconType m_current_type = ToBeDeleted;

    IconType type() const;
    QString name() const;
    bool has(IconType type) const;
    QIcon icon() const;
    void remove(IconType type);
    void replace(IconType type, const QIcon& icon,
                 const QString& path = QString(), qint64 lastmodified = 0);
    void replaceFile(IconType type, const QString& path,
                     const QByteArray& format, qint64 lastmodified = 0);
    void replace(IconType type, const QString& key);
    bool isBuiltIn() const;
    QString getFilePath() const;
};

Q_DECLARE_TYPEINFO(MMCImage, Q_RELOCATABLE_TYPE);
Q_DECLARE_TYPEINFO(MMCIcon, Q_RELOCATABLE_TYPE);
