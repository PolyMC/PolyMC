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
#include "Exception.h"

#include <QFile>
#include <QTextStream>
#include <QStringList>
#include <QDebug>

using namespace Qt::StringLiterals;

INIFile::INIFile()
{
}

QString INIFile::unescape(const QString& text)
{
    QString output;
    QChar previous = QChar::Null;
    for (const auto c : text)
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

QString INIFile::escape(const QString& text)
{
    QString output;
    for (const auto c : text)
    {
        if (c == u'\n')
        {
            output += u"\\n"_s;
        }
        else if (c == u'\t')
        {
            output += u"\\t"_s;
        }
        else if (c == u'\\')
        {
            output += u"\\\\"_s;
        }
        else if (c == u'#')
        {
            output += u"\\#"_s;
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

    try
    {
        FS::write(path, output);
    }
    catch (const Exception& e)
    {
        qCCritical(lcLauncher) << e.what();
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

bool INIFile::loadFile(const QByteArray& data)
{
    clear();
    QTextStream stream(data);

    const QStringList lines = stream.readAll().split(u'\n');
    for (QString line : lines)
    {
        // Ignore comments.
        // Start before the first character, so a # at the start of the line is
        // found too
        int comment_index = -1;
        // Search for comments until an unescaped # is found
        while ((comment_index = line.indexOf(u'#', comment_index + 1)) != -1)
        {
            int backslashes = 0;
            for (int j = comment_index - 1; j >= 0 && line.at(j) == u'\\'; --j)
            {
                ++backslashes;
            }
            if (backslashes % 2 == 1)
            {
                continue;
            }
            // Cut at this (unescaped) #, not at the first one, which may be an
            // escaped one
            line = line.left(comment_index).trimmed();
            break;
        }

        const int equals_index = line.indexOf(u'=');
        if (equals_index == -1)
        {
            continue;
        }
        const QString key = line.left(equals_index).trimmed();
        const QString value_text =
            unescape(line.right(line.length() - equals_index - 1).trimmed());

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
