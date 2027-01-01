// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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
 *      Copyright 2021 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "ATLOptionalModSelection.h"

#include <QRegularExpression>

#include <utility>

using namespace Qt::StringLiterals;

namespace ATLauncher
{

namespace
{

QString normalizePackKey(const QString& value)
{
    static const QRegularExpression non_alnum(u"[^A-Za-z0-9]"_s);
    QString normalized = value;
    normalized.remove(non_alnum);
    return normalized.toLower();
}

}  // namespace

QVector<VersionMod> collectOptionalMods(const PackVersion& version)
{
    QVector<VersionMod> optional_mods;
    for (const auto& mod : std::as_const(version.mods))
    {
        if (mod.optional)
        {
            optional_mods.push_back(mod);
        }
    }
    return optional_mods;
}

bool shareCodeMatchesPack(const ShareCode& share_code, const QString& pack_name,
                          const QString& pack_safe_name)
{
    if (share_code.pack.isEmpty())
    {
        return false;
    }
    const QString share_key = normalizePackKey(share_code.pack);
    if (share_key.isEmpty())
    {
        return false;
    }
    return share_key == normalizePackKey(pack_safe_name) ||
           share_key == normalizePackKey(pack_name);
}

OptionalModSelection::OptionalModSelection(QVector<VersionMod> mods)
    : m_mods(std::move(mods))
{
    for (int i = 0; i < m_mods.size(); ++i)
    {
        const auto& mod = m_mods.at(i);
        m_index[mod.name] = i;
        m_selection[mod.name] = false;
    }

    selectDefaults();
}

int OptionalModSelection::indexOf(const QString& name) const
{
    return m_index.value(name, -1);
}

bool OptionalModSelection::isSelected(const QString& name) const
{
    return m_selection.value(name, false);
}

QVector<QString> OptionalModSelection::selectedMods() const
{
    QVector<QString> result;
    for (const auto& mod : std::as_const(m_mods))
    {
        if (m_selection.value(mod.name, false))
        {
            result.push_back(mod.name);
        }
    }
    return result;
}

void OptionalModSelection::clearAll()
{
    for (const auto& mod : std::as_const(m_mods))
    {
        m_selection[mod.name] = false;
    }
    m_dependants.clear();
}

void OptionalModSelection::selectDefaults()
{
    clearAll();
    for (int i = 0; i < m_mods.size(); ++i)
    {
        if (m_mods.at(i).selected)
        {
            setMod(i, true);
        }
    }
}

void OptionalModSelection::selectRecommended()
{
    clearAll();
    for (int i = 0; i < m_mods.size(); ++i)
    {
        if (m_mods.at(i).recommended)
        {
            setMod(i, true);
        }
    }
}

void OptionalModSelection::setMod(int index, bool enable,
                                  QVector<int>* changed_rows)
{
    QSet<QPair<int, bool>> visited;
    setModImpl(index, enable, visited, changed_rows);
}

void OptionalModSelection::setModImpl(int index, bool enable,
                                      QSet<QPair<int, bool>>& visited,
                                      QVector<int>* changed_rows)
{
    if (index < 0 || index >= m_mods.size())
    {
        return;
    }

    const QPair<int, bool> visit_key(index, enable);
    if (visited.contains(visit_key))
    {
        return;
    }

    const auto& mod = m_mods.at(index);
    if (m_selection.value(mod.name, false) == enable)
    {
        return;
    }

    visited.insert(visit_key);
    m_selection[mod.name] = enable;

    // Disable other mods in the same mutually exclusive group.
    if (enable && !mod.group.isEmpty())
    {
        for (int i = 0; i < m_mods.size(); ++i)
        {
            if (index == i)
            {
                continue;
            }
            if (mod.group == m_mods.at(i).group)
            {
                setModImpl(i, false, visited, changed_rows);
            }
        }
    }

    for (const auto& dependency_name : std::as_const(mod.depends))
    {
        if (dependency_name == mod.name)
        {
            continue;
        }
        // Only optional mods are in this list; a dependency on a required mod
        // isn't ours to change.
        if (!m_index.contains(dependency_name))
        {
            continue;
        }
        const int dependency_index = m_index.value(dependency_name);
        const auto& dependency_mod = m_mods.at(dependency_index);

        if (enable)
        {
            setModImpl(dependency_index, true, visited, changed_rows);
            // Enabling a dependency may have disabled this mod (e.g. via a
            // mutually exclusive group conflict). Do not record a disabled mod
            // as a dependant or keep enabling remaining dependencies.
            if (!m_selection.value(mod.name, false))
            {
                if (dependency_mod.effectively_hidden &&
                    m_dependants.value(dependency_name).isEmpty())
                {
                    setModImpl(dependency_index, false, visited, changed_rows);
                }
                break;
            }
            if (!m_selection.value(dependency_name, false))
            {
                // Dependency could not remain enabled (e.g. impossible cyclic
                // mutually exclusive conflict); disable this mod cleanly.
                setModImpl(index, false, visited, changed_rows);
                break;
            }
            auto& dependants = m_dependants[dependency_name];
            if (!dependants.contains(mod.name))
            {
                dependants.append(mod.name);
            }
        }
        else
        {
            auto& dependants = m_dependants[dependency_name];
            dependants.removeAll(mod.name);
            if (dependency_mod.effectively_hidden && dependants.isEmpty())
            {
                setModImpl(dependency_index, false, visited, changed_rows);
            }
        }
    }

    // Disable mods that depend on this one when disabling it.
    if (!enable)
    {
        // Copy intentionally: disabling dependants mutates m_dependants.
        const auto dependants = m_dependants.value(mod.name);
        for (const auto& dependant_name : dependants)
        {
            if (!m_index.contains(dependant_name))
            {
                continue;
            }
            setModImpl(m_index.value(dependant_name), false, visited,
                       changed_rows);
        }
    }

    if (changed_rows && !changed_rows->contains(index))
    {
        changed_rows->append(index);
    }
}

void OptionalModSelection::applyShareCode(const ShareCode& share_code)
{
    clearAll();
    for (const auto& mod : std::as_const(share_code.mods))
    {
        if (mod.selected && m_index.contains(mod.name))
        {
            setMod(m_index.value(mod.name), true);
        }
    }
}

Result<> OptionalModSelection::applyExplicitMods(const QStringList& mod_names)
{
    QVector<int> resolved_indices;
    resolved_indices.reserve(mod_names.size());

    for (const QString& raw_name : mod_names)
    {
        const QString trimmed = raw_name.trimmed();
        if (trimmed.isEmpty())
        {
            return Unexpected(u"Optional mod name must not be empty."_s);
        }

        const auto exact_it = m_index.constFind(trimmed);
        if (exact_it != m_index.cend())
        {
            resolved_indices.append(exact_it.value());
            continue;
        }

        QVector<int> matches;
        for (int i = 0; i < m_mods.size(); ++i)
        {
            if (m_mods.at(i).name.compare(trimmed, Qt::CaseInsensitive) == 0)
            {
                matches.append(i);
            }
        }

        if (matches.isEmpty())
        {
            return Unexpected(u"Unknown optional mod: %1"_s.arg(trimmed));
        }
        if (matches.size() > 1)
        {
            return Unexpected(u"Ambiguous optional mod name: %1"_s.arg(trimmed));
        }
        resolved_indices.append(matches.first());
    }

    clearAll();
    for (const int idx : resolved_indices)
    {
        setMod(idx, true);
    }
    for (const int idx : resolved_indices)
    {
        const auto& mod = m_mods.at(idx);
        if (!m_selection.value(mod.name, false))
        {
            if (!mod.group.isEmpty())
            {
                return Unexpected(
                    u"Optional mod '%1' conflicts with another selected mod in "
                    "mutually exclusive group '%2'."_s.arg(mod.name,
                                                            mod.group));
            }
            return Unexpected(
                u"Optional mod '%1' conflicts with another selected optional "
                "mod."_s.arg(mod.name));
        }
    }
    return {};
}

QStringList OptionalModSelection::warningsForSelected(
    const PackVersion& version) const
{
    QStringList warnings;
    for (const auto& mod : std::as_const(m_mods))
    {
        if (!m_selection.value(mod.name, false))
        {
            continue;
        }
        if (!mod.warning.isEmpty() && version.warnings.contains(mod.warning))
        {
            warnings.append(
                u"%1: %2"_s.arg(mod.name, version.warnings.value(mod.warning)));
        }
    }
    return warnings;
}

}  // namespace ATLauncher
