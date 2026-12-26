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

#include "settings/INIFile.h"
#include "Logging.h"
#include <FileSystem.h>

#include <QDebug>
#include <QFile>

using namespace Qt::StringLiterals;

INIFile::INIFile()
{
}

QString INIFile::unescape(QStringView text)
{
    QString output;
    output.reserve(text.size());
    QChar previous = QChar::Null;
    for (const QChar c : text)
    {
        if (previous == u'\\')
        {
            if (c == u'n')
            {
                output += u'\n';
            }
            else if (c == u't')
            {
                output += u'\t';
            }
            else if (c == u'#')
            {
                output += u'#';
            }
            else
            {
                output += c;
            }
            previous = QChar::Null;
        }
        else
        {
            if (c == u'\\')
            {
                previous = c;
                continue;
            }
            output += c;
            previous = QChar::Null;
        }
    }
    return output;
}

QString INIFile::escape(QStringView text)
{
    QString output;
    output.reserve(text.size());
    for (const QChar c : text)
    {
        if (c == u'\n')
        {
            output += "\\n"_L1;
        }
        else if (c == u'\t')
        {
            output += "\\t"_L1;
        }
        else if (c == u'\\')
        {
            output += "\\\\"_L1;
        }
        else if (c == u'#')
        {
            output += "\\#"_L1;
        }
        else
        {
            output += c;
        }
    }
    return output;
}

bool INIFile::saveFile(const QString& path)
{
    QByteArray output;
    for (auto it = constBegin(); it != constEnd(); ++it)
    {
        const QString value = escape(it.value().toString());
        output.append(it.key().toUtf8());
        output.append('=');
        output.append(value.toUtf8());
        output.append('\n');
    }

    if (const auto res = FS::write(path, output); !res)
    {
        qCCritical(lcLauncher) << res.error();
        return false;
    }

    return true;
}

bool INIFile::loadFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
    {
        return false;
    }
    const bool success = loadFile(file.readAll());
    file.close();
    return success;
}

bool INIFile::loadFile(QByteArrayView data)
{
    clear();
    const QString text = QString::fromUtf8(data);
    QStringView text_view = text;
    if (text_view.startsWith(QChar(0xFEFF)))
    {
        text_view = text_view.sliced(1);
    }

    for (QStringView line : text_view.tokenize(u'\n'))
    {
        if (line.endsWith(u'\r'))
        {
            line.chop(1);
        }
        // Ignore comments.
        // Start before the first character, so a # at the start of the line is
        // found too
        qsizetype comment_index = -1;
        // Search for comments until an unescaped # is found
        while ((comment_index = line.indexOf(u'#', comment_index + 1)) != -1)
        {
            int backslashes = 0;
            for (qsizetype j = comment_index - 1; j >= 0 && line.at(j) == u'\\';
                 --j)
            {
                ++backslashes;
            }
            if (backslashes % 2 == 1)
            {
                continue;
            }
            // Cut at this (unescaped) #, not at the first one, which may be an
            // escaped one
            line = line.first(comment_index).trimmed();
            break;
        }

        const qsizetype equals_index = line.indexOf(u'=');
        if (equals_index == -1)
        {
            continue;
        }
        const QString key = line.first(equals_index).trimmed().toString();
        const QString value_text =
            unescape(line.sliced(equals_index + 1).trimmed());

        this->operator[](key) = QVariant(value_text);
    }

    return true;
}

QVariant INIFile::get(const QString& key, const QVariant& def) const
{
    if (!this->contains(key))
    {
        return def;
    }
    return this->operator[](key);
}

void INIFile::set(const QString& key, const QVariant& value)
{
    this->operator[](key) = value;
}
