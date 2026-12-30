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

#pragma once

#include <QString>
#include <QStringView>
#include <QList>

class QUrl;

class Version
{
public:
    Version(const QString& str);
    Version() noexcept = default;

    bool operator<(const Version& other) const noexcept;
    bool operator<=(const Version& other) const noexcept;
    bool operator>(const Version& other) const noexcept;
    bool operator>=(const Version& other) const noexcept;
    bool operator==(const Version& other) const noexcept;
    bool operator!=(const Version& other) const noexcept;

    QString toString() const noexcept
    {
        return m_string;
    }

    bool isPreAuthlib() const;
    bool supportsFabricOrQuilt() const;
    bool supportsNeoForge() const;
    bool supportsLiteLoader() const;

private:
    QString m_string;
    struct Section
    {
        explicit Section(QStringView text) : m_full_string(text.toString())
        {
            qsizetype cutoff = text.size();
            for (qsizetype i = 0; i < text.size(); i++)
            {
                if (!text[i].isDigit())
                {
                    cutoff = i;
                    break;
                }
            }

            const QStringView number_part = text.first(cutoff);
            if (!number_part.isEmpty())
            {
                bool ok = false;
                m_num_part = number_part.toULongLong(&ok);
                m_num_valid = ok;
            }
            const QStringView string_part = text.sliced(cutoff);
            if (!string_part.isEmpty())
            {
                m_string_part = string_part.toString();
            }
        }
        explicit Section() noexcept = default;
        bool m_num_valid = false;
        quint64 m_num_part = 0;
        QString m_string_part;
        QString m_full_string;

        inline bool operator!=(const Section& other) const noexcept
        {
            if (m_num_valid && other.m_num_valid)
            {
                return m_num_part != other.m_num_part ||
                       m_string_part != other.m_string_part;
            }
            return m_full_string != other.m_full_string;
        }
        inline bool operator<(const Section& other) const noexcept
        {
            if (m_num_valid && other.m_num_valid)
            {
                if (m_num_part < other.m_num_part)
                {
                    return true;
                }
                if (m_num_part == other.m_num_part &&
                    m_string_part < other.m_string_part)
                {
                    return true;
                }
                return false;
            }
            return m_full_string < other.m_full_string;
        }
        inline bool operator>(const Section& other) const noexcept
        {
            if (m_num_valid && other.m_num_valid)
            {
                if (m_num_part > other.m_num_part)
                {
                    return true;
                }
                if (m_num_part == other.m_num_part &&
                    m_string_part > other.m_string_part)
                {
                    return true;
                }
                return false;
            }
            return m_full_string > other.m_full_string;
        }
    };
    int m_era = 0;
    QList<Section> m_sections;

    void parse();
};

Q_DECLARE_TYPEINFO(Version, Q_RELOCATABLE_TYPE);
