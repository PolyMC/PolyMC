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

#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <memory>
#include <utility>

#include "settings/INIFile.h"

class SettingsObject;

using SettingsObjectPtr = std::shared_ptr<SettingsObject>;
using SettingsObjectWeakPtr = std::weak_ptr<SettingsObject>;

class SettingsObject final : public QObject
{
    Q_OBJECT
public:
    class Lock
    {
    public:
        explicit Lock(SettingsObjectPtr locked) : m_locked(std::move(locked))
        {
            if (m_locked)
            {
                m_locked->suspendSave();
            }
        }
        ~Lock()
        {
            if (m_locked)
            {
                m_locked->resumeSave();
            }
        }

        [[nodiscard]] bool unlock()
        {
            if (!m_locked)
            {
                return true;
            }
            const bool ok = m_locked->resumeSave();
            m_locked.reset();
            return ok;
        }

    private:
        SettingsObjectPtr m_locked;
    };

    explicit SettingsObject(const QString& path, QObject* parent = nullptr);
    ~SettingsObject() override = default;

    [[nodiscard]] QString filePath() const
    {
        return m_file_path;
    }
    void setFilePath(const QString& path)
    {
        m_file_path = path;
    }

    void registerSetting(QStringList synonyms, const QVariant& fallback = {});
    void registerSetting(const QString& id, const QVariant& fallback = {})
    {
        registerSetting(QStringList(id), fallback);
    }

    void registerOverride(SettingsObjectPtr parent, const QString& id,
                          QStringList gates);
    void registerOverride(SettingsObjectPtr parent, const QString& id,
                          const QString& gate)
    {
        registerOverride(std::move(parent), id, QStringList(gate));
    }

    void registerPassthrough(SettingsObjectPtr parent, const QString& id,
                             QStringList gates = {});

    [[nodiscard]] QVariant get(const QString& id) const;
    [[nodiscard]] QVariant getStored(const QString& id) const;
    [[nodiscard]] bool hasStoredValue(const QString& id) const;
    [[nodiscard]] QVariant defaultValue(const QString& id) const;
    bool set(const QString& id, const QVariant& value);
    bool reset(const QString& id);
    [[nodiscard]] bool contains(const QString& id) const;

    bool reload();
    void suspendSave();
    bool resumeSave();
    void setReadOnly(bool readonly) noexcept
    {
        m_read_only = readonly;
    }
    [[nodiscard]] bool isReadOnly() const noexcept
    {
        return m_read_only;
    }

Q_SIGNALS:
    void settingChanged(const QString& id, const QVariant& value);
    void settingReset(const QString& id);

private:
    enum class Mode
    {
        Plain,
        Override,
        Passthrough,
    };

    struct Entry
    {
        Mode m_mode = Mode::Plain;
        QStringList m_keys;
        QVariant m_default;
        SettingsObjectPtr m_parent;
        QStringList m_gates;
    };

    [[nodiscard]] bool isGateOpen(const Entry& entry) const;
    [[nodiscard]] QVariant retrieveOwnValue(const Entry& entry) const;
    bool writeOwnValue(const Entry& entry, const QVariant& value);
    bool removeOwnKeys(const Entry& entry);
    bool doSave();

    INIFile m_ini;
    QString m_file_path;
    QHash<QString, Entry> m_entries;
    int m_suspend_save_count = 0;
    bool m_do_save = false;
    bool m_read_only = false;
};
