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

void OptionalModSelection::rebuildDependants()
{
    m_dependants.clear();
    for (const auto& mod : std::as_const(m_mods))
    {
        if (!m_selection.value(mod.name, false))
        {
            continue;
        }
        for (const auto& dep_name : std::as_const(mod.depends))
        {
            if (dep_name == mod.name || !m_index.contains(dep_name))
            {
                continue;
            }
            auto& dependants = m_dependants[dep_name];
            if (!dependants.contains(mod.name))
            {
                dependants.append(mod.name);
            }
        }
    }
}

void OptionalModSelection::pruneUnreachableHiddenMods(
    const QSet<int>& disabled_seeds, const QSet<int>& protected_indices)
{
    if (disabled_seeds.isEmpty())
    {
        return;
    }

    QSet<int> candidate_hidden;
    QSet<int> visited;
    QVector<int> queue(disabled_seeds.cbegin(), disabled_seeds.cend());
    while (!queue.isEmpty())
    {
        const int cur = queue.takeLast();
        if (visited.contains(cur))
        {
            continue;
        }
        visited.insert(cur);
        for (const auto& dep_name : std::as_const(m_mods.at(cur).depends))
        {
            const auto it = m_index.constFind(dep_name);
            if (it == m_index.cend())
            {
                continue;
            }
            const int dep_idx = it.value();
            if (!visited.contains(dep_idx))
            {
                queue.append(dep_idx);
            }
            if (!protected_indices.contains(dep_idx) &&
                m_mods.at(dep_idx).effectively_hidden &&
                m_selection.value(m_mods.at(dep_idx).name, false))
            {
                candidate_hidden.insert(dep_idx);
            }
        }
    }

    if (candidate_hidden.isEmpty())
    {
        return;
    }

    QSet<int> reachable;
    QVector<int> reach_queue;
    for (int i = 0; i < m_mods.size(); ++i)
    {
        if (m_selection.value(m_mods.at(i).name, false) &&
            !candidate_hidden.contains(i))
        {
            reachable.insert(i);
            reach_queue.append(i);
        }
    }
    while (!reach_queue.isEmpty())
    {
        const int cur = reach_queue.takeLast();
        for (const auto& dep_name : std::as_const(m_mods.at(cur).depends))
        {
            const auto it = m_index.constFind(dep_name);
            if (it == m_index.cend())
            {
                continue;
            }
            const int dep_idx = it.value();
            if (m_selection.value(m_mods.at(dep_idx).name, false) &&
                !reachable.contains(dep_idx))
            {
                reachable.insert(dep_idx);
                reach_queue.append(dep_idx);
            }
        }
    }

    for (const int idx : candidate_hidden)
    {
        if (!reachable.contains(idx))
        {
            m_selection[m_mods.at(idx).name] = false;
        }
    }
}

void OptionalModSelection::setMod(int index, bool enable,
                                  QVector<int>* changed_rows)
{
    if (index < 0 || index >= m_mods.size())
    {
        return;
    }

    const auto& target_mod = m_mods.at(index);
    if (m_selection.value(target_mod.name, false) == enable)
    {
        return;
    }

    const QMap<QString, bool> before_selection = m_selection;

    if (enable)
    {
        // Compute transitive dependency closure of `index` iteratively.
        QSet<int> closure;
        QVector<int> queue = {index};
        while (!queue.isEmpty())
        {
            const int cur = queue.takeLast();
            if (closure.contains(cur))
            {
                continue;
            }
            closure.insert(cur);
            for (const auto& dep_name : std::as_const(m_mods.at(cur).depends))
            {
                const auto it = m_index.constFind(dep_name);
                if (it != m_index.cend() && !closure.contains(it.value()))
                {
                    queue.append(it.value());
                }
            }
        }

        // Verify the closure itself does not require two mutually exclusive
        // mods from the same group.
        QSet<QString> closure_groups;
        for (const int idx : closure)
        {
            const QString& grp = m_mods.at(idx).group;
            if (!grp.isEmpty())
            {
                if (closure_groups.contains(grp))
                {
                    return;
                }
                closure_groups.insert(grp);
            }
        }

        // Disable currently-selected mods outside `closure` in conflicting
        // groups, plus any selected mods that transitively depend on them.
        QSet<int> to_disable;
        QVector<int> disable_queue;
        for (int i = 0; i < m_mods.size(); ++i)
        {
            if (!closure.contains(i) &&
                m_selection.value(m_mods.at(i).name, false) &&
                !m_mods.at(i).group.isEmpty() &&
                closure_groups.contains(m_mods.at(i).group))
            {
                to_disable.insert(i);
                disable_queue.append(i);
            }
        }
        while (!disable_queue.isEmpty())
        {
            const int cur = disable_queue.takeLast();
            const QString& cur_name = m_mods.at(cur).name;
            for (int i = 0; i < m_mods.size(); ++i)
            {
                if (to_disable.contains(i) ||
                    !m_selection.value(m_mods.at(i).name, false))
                {
                    continue;
                }
                if (m_mods.at(i).depends.contains(cur_name))
                {
                    to_disable.insert(i);
                    disable_queue.append(i);
                }
            }
        }

        for (const int idx : to_disable)
        {
            m_selection[m_mods.at(idx).name] = false;
        }
        for (const int idx : closure)
        {
            m_selection[m_mods.at(idx).name] = true;
        }
        pruneUnreachableHiddenMods(to_disable, closure);
    }
    else
    {
        // Disable `index` and any selected mods transitively depending on it.
        QSet<int> to_disable = {index};
        QVector<int> disable_queue = {index};
        while (!disable_queue.isEmpty())
        {
            const int cur = disable_queue.takeLast();
            const QString& cur_name = m_mods.at(cur).name;
            for (int i = 0; i < m_mods.size(); ++i)
            {
                if (to_disable.contains(i) ||
                    !m_selection.value(m_mods.at(i).name, false))
                {
                    continue;
                }
                if (m_mods.at(i).depends.contains(cur_name))
                {
                    to_disable.insert(i);
                    disable_queue.append(i);
                }
            }
        }

        for (const int idx : to_disable)
        {
            m_selection[m_mods.at(idx).name] = false;
        }
        pruneUnreachableHiddenMods(to_disable, {});
    }

    rebuildDependants();

    if (changed_rows)
    {
        for (int i = 0; i < m_mods.size(); ++i)
        {
            const QString& name = m_mods.at(i).name;
            if (m_selection.value(name, false) !=
                before_selection.value(name, false))
            {
                changed_rows->append(i);
            }
        }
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

    const auto saved_selection = m_selection;
    const auto saved_dependants = m_dependants;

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
            m_selection = saved_selection;
            m_dependants = saved_dependants;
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
