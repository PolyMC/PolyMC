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
 */

#pragma once

#include <QRegularExpression>
#include <QString>
#include <QStringView>

class PathMatcher
{
public:
    PathMatcher() = default;

    explicit PathMatcher(const QString& pattern, bool casesensitive = true)
        : m_regexp(pattern,
                   casesensitive ? QRegularExpression::NoPatternOption
                                 : QRegularExpression::CaseInsensitiveOption),
          m_active(!pattern.isEmpty()),
          m_only_filename(!pattern.contains(u'/'))
    {
        if (m_active)
        {
            m_regexp.optimize();
        }
    }

    bool isValid() const noexcept
    {
        return m_active;
    }

    bool matches(QStringView path) const
    {
        if (!m_active)
        {
            return false;
        }
        if (m_only_filename)
        {
            const qsizetype slash = path.lastIndexOf(u'/');
            if (slash != -1)
            {
                path = path.sliced(slash + 1);
            }
        }
        return m_regexp.matchView(path).hasMatch();
    }

private:
    QRegularExpression m_regexp;
    bool m_active = false;
    bool m_only_filename = false;
};
