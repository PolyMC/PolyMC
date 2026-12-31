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

#include <QObject>

#include <memory>

class QSocketNotifier;

namespace Cli
{

class InterruptWatcher : public QObject
{
    Q_OBJECT
    Q_DISABLE_COPY_MOVE(InterruptWatcher)

public:
    explicit InterruptWatcher(QObject* parent = nullptr);
    ~InterruptWatcher() override;

    bool install();
    void uninstall();
    void setOneShot(bool one_shot) noexcept;

Q_SIGNALS:
    void interrupted();

private Q_SLOTS:
#ifndef Q_OS_WIN
    void onPipeReadable();
#else
    void onWinCtrlEvent();
#endif

private:
    bool m_installed = false;
    bool m_one_shot = true;
#ifndef Q_OS_WIN
    int m_read_fd = -1;
    int m_write_fd = -1;
    QSocketNotifier* m_notifier = nullptr;
    struct SavedSignals;
    std::unique_ptr<SavedSignals> m_saved_signals;
#endif
};

}  // namespace Cli
