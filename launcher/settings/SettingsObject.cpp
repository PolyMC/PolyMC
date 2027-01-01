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

#include "settings/SettingsObject.h"
#include "Logging.h"

#include <QDebug>
#include <utility>

using namespace Qt::StringLiterals;

SettingsObject::SettingsObject(const QString& path, QObject* parent)
    : QObject(parent), m_file_path(path)
{
    m_ini.loadFile(path);
}

void SettingsObject::registerSetting(QStringList synonyms,
                                     const QVariant& fallback)
{
    if (synonyms.isEmpty())
    {
        return;
    }
    const QString id = synonyms.first();
    if (m_entries.contains(id))
    {
        qCCritical(lcLauncher)
            << u"Failed to register setting %1. ID already exists."_s.arg(id);
        return;
    }
    Entry entry;
    entry.m_mode = Mode::Plain;
    entry.m_keys = std::move(synonyms);
    entry.m_default = fallback;
    m_entries.insert(id, std::move(entry));
}

void SettingsObject::registerOverride(SettingsObjectPtr parent,
                                      const QString& id, QStringList gates)
{
    if (!parent || gates.isEmpty())
    {
        return;
    }
    const auto parent_it = parent->m_entries.constFind(id);
    if (parent_it == parent->m_entries.constEnd())
    {
        return;
    }
    if (m_entries.contains(id))
    {
        qCCritical(lcLauncher)
            << u"Failed to register setting %1. ID already exists."_s.arg(id);
        return;
    }
    Entry entry;
    entry.m_mode = Mode::Override;
    entry.m_keys = parent_it->m_keys;
    entry.m_parent = std::move(parent);
    entry.m_gates = std::move(gates);
    m_entries.insert(id, std::move(entry));
}

void SettingsObject::registerPassthrough(SettingsObjectPtr parent,
                                         const QString& id, QStringList gates)
{
    if (!parent)
    {
        return;
    }
    const auto parent_it = parent->m_entries.constFind(id);
    if (parent_it == parent->m_entries.constEnd())
    {
        return;
    }
    if (m_entries.contains(id))
    {
        qCCritical(lcLauncher)
            << u"Failed to register setting %1. ID already exists."_s.arg(id);
        return;
    }
    Entry entry;
    entry.m_mode = Mode::Passthrough;
    entry.m_keys = parent_it->m_keys;
    entry.m_parent = std::move(parent);
    entry.m_gates = std::move(gates);
    m_entries.insert(id, std::move(entry));
}

bool SettingsObject::isGateOpen(const Entry& entry) const
{
    for (const QString& gate : entry.m_gates)
    {
        if (get(gate).toBool())
        {
            return true;
        }
    }
    return false;
}

QVariant SettingsObject::retrieveOwnValue(const Entry& entry) const
{
    for (const QString& key : entry.m_keys)
    {
        if (m_ini.contains(key))
        {
            return m_ini[key];
        }
    }
    return {};
}

bool SettingsObject::writeOwnValue(const Entry& entry, const QVariant& value)
{
    if (!value.isValid())
    {
        return removeOwnKeys(entry);
    }

    const QString& primary_key = entry.m_keys.first();
    const auto existing = m_ini.constFind(primary_key);
    bool changed = existing == m_ini.constEnd() ||
                   existing.value().toString() != value.toString();
    if (changed)
    {
        m_ini.set(primary_key, value);
    }
    for (qsizetype i = 1; i < entry.m_keys.size(); ++i)
    {
        if (m_ini.remove(entry.m_keys.at(i)) > 0)
        {
            changed = true;
        }
    }
    if (changed)
    {
        return doSave();
    }
    return true;
}

bool SettingsObject::removeOwnKeys(const Entry& entry)
{
    bool changed = false;
    for (const QString& key : entry.m_keys)
    {
        if (m_ini.remove(key) > 0)
        {
            changed = true;
        }
    }
    if (changed)
    {
        return doSave();
    }
    return true;
}

bool SettingsObject::doSave()
{
    if (m_read_only)
    {
        return true;
    }
    if (m_suspend_save_count > 0)
    {
        m_do_save = true;
        return true;
    }
    return m_ini.saveFile(m_file_path);
}

QVariant SettingsObject::get(const QString& id) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        return {};
    }
    const Entry& entry = it.value();
    if (entry.m_mode == Mode::Plain)
    {
        const QVariant value = retrieveOwnValue(entry);
        return value.isValid() ? value : entry.m_default;
    }
    if (isGateOpen(entry))
    {
        const QVariant value = retrieveOwnValue(entry);
        if (value.isValid())
        {
            return value;
        }
    }
    return entry.m_parent->get(id);
}

QVariant SettingsObject::getStored(const QString& id) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        return {};
    }
    const Entry& entry = it.value();
    if (entry.m_mode == Mode::Override)
    {
        const QVariant value = retrieveOwnValue(entry);
        return value.isValid() ? value : entry.m_parent->get(id);
    }
    return get(id);
}

bool SettingsObject::hasStoredValue(const QString& id) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        return false;
    }
    return retrieveOwnValue(it.value()).isValid();
}

QVariant SettingsObject::defaultValue(const QString& id) const
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        return {};
    }
    const Entry& entry = it.value();
    if (entry.m_mode == Mode::Plain)
    {
        return entry.m_default;
    }
    if (entry.m_mode == Mode::Override || isGateOpen(entry))
    {
        return entry.m_parent->get(id);
    }
    return entry.m_parent->defaultValue(id);
}

bool SettingsObject::set(const QString& id, const QVariant& value)
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        qCCritical(lcLauncher)
            << u"Error changing setting %1. Setting doesn't exist."_s.arg(id);
        return false;
    }
    const Entry& entry = it.value();
    if (entry.m_mode == Mode::Passthrough && !isGateOpen(entry))
    {
        return entry.m_parent->set(id, value);
    }
    const bool saved = writeOwnValue(entry, value);
    Q_EMIT settingChanged(id, value);
    return saved;
}

bool SettingsObject::reset(const QString& id)
{
    const auto it = m_entries.constFind(id);
    if (it == m_entries.constEnd())
    {
        return false;
    }
    const Entry& entry = it.value();
    if (entry.m_mode == Mode::Passthrough && !isGateOpen(entry))
    {
        return entry.m_parent->reset(id);
    }
    const bool saved = removeOwnKeys(entry);
    Q_EMIT settingReset(id);
    return saved;
}

bool SettingsObject::contains(const QString& id) const
{
    return m_entries.contains(id);
}

bool SettingsObject::reload()
{
    if (!m_ini.loadFile(m_file_path))
    {
        return false;
    }
    const QStringList keys = m_entries.keys();
    for (const QString& key : keys)
    {
        Q_EMIT settingChanged(key, get(key));
    }
    return true;
}

void SettingsObject::suspendSave()
{
    ++m_suspend_save_count;
}

bool SettingsObject::resumeSave()
{
    if (m_suspend_save_count > 0)
    {
        --m_suspend_save_count;
    }
    if (m_suspend_save_count == 0 && m_do_save)
    {
        m_do_save = false;
        if (m_read_only)
        {
            return true;
        }
        return m_ini.saveFile(m_file_path);
    }
    return true;
}

#include "moc_SettingsObject.cpp"
