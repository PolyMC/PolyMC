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

#include "cli/InterruptWatcher.h"

#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QSocketNotifier>

#include <atomic>
#include <cerrno>
#include <csignal>
#include <utility>

#ifdef Q_OS_WIN
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace Cli
{

namespace InterruptWatcherDetail
{

#ifndef Q_OS_WIN
static_assert(std::atomic<bool>::is_always_lock_free,
              "Interrupt signal handler requires lock-free atomic<bool>");

QMutex g_interrupt_mutex;
bool g_interrupt_in_use = false;
// Process-lifetime self-pipe: never closed after creation so a signal handler
// executing concurrently on another thread can never write to a reused FD.
int g_pipe_read_fd = -1;
int g_pipe_write_fd = -1;
std::atomic<bool> g_interrupt_armed{false};

void posixInterruptSignalHandler(int sig) noexcept
{
    const int saved_errno = errno;
    if (g_interrupt_armed.load(std::memory_order_acquire))
    {
        const unsigned char byte = static_cast<unsigned char>(sig);
        if (::write(g_pipe_write_fd, &byte, 1) < 0)
        {
        }
    }
    errno = saved_errno;
}

bool setFdFlags(int fd) noexcept
{
    const int fd_flags = ::fcntl(fd, F_GETFD);
    if (fd_flags == -1 || ::fcntl(fd, F_SETFD, fd_flags | FD_CLOEXEC) == -1)
    {
        return false;
    }
    const int status_flags = ::fcntl(fd, F_GETFL);
    if (status_flags == -1 ||
        ::fcntl(fd, F_SETFL, status_flags | O_NONBLOCK) == -1)
    {
        return false;
    }
    return true;
}

bool ensureInterruptPipeLocked() noexcept
{
    if (g_pipe_read_fd >= 0 && g_pipe_write_fd >= 0)
    {
        return true;
    }
    int fds[2] = {-1, -1};
    if (::pipe(fds) != 0)
    {
        return false;
    }
    if (!setFdFlags(fds[0]) || !setFdFlags(fds[1]))
    {
        ::close(fds[0]);
        ::close(fds[1]);
        return false;
    }
    g_pipe_read_fd = fds[0];
    g_pipe_write_fd = fds[1];
    return true;
}

void drainInterruptPipeLocked() noexcept
{
    if (g_pipe_read_fd < 0)
    {
        return;
    }
    unsigned char buffer[32];
    for (;;)
    {
        const ssize_t n = ::read(g_pipe_read_fd, buffer, sizeof(buffer));
        if (n > 0)
        {
            continue;
        }
        if (n == -1 && errno == EINTR)
        {
            continue;
        }
        break;
    }
}
#else
QMutex g_win_interrupt_mutex;
InterruptWatcher* g_win_interrupt_target = nullptr;

BOOL WINAPI winConsoleCtrlHandler(DWORD ctrl_type)
{
    if (ctrl_type != CTRL_C_EVENT && ctrl_type != CTRL_BREAK_EVENT)
    {
        return FALSE;
    }
    QMutexLocker locker(&g_win_interrupt_mutex);
    if (g_win_interrupt_target)
    {
        QMetaObject::invokeMethod(g_win_interrupt_target, "onWinCtrlEvent",
                                  Qt::QueuedConnection);
        return TRUE;
    }
    return FALSE;
}
#endif

}  // namespace InterruptWatcherDetail

#ifndef Q_OS_WIN
struct InterruptWatcher::SavedSignals
{
    struct sigaction m_sigint{};
    struct sigaction m_sigterm{};
};
#endif

InterruptWatcher::InterruptWatcher(QObject* parent) : QObject(parent)
{
}

InterruptWatcher::~InterruptWatcher()
{
    uninstall();
}

bool InterruptWatcher::install()
{
    if (m_installed)
    {
        return true;
    }

#ifndef Q_OS_WIN
    QMutexLocker locker(&InterruptWatcherDetail::g_interrupt_mutex);
    if (InterruptWatcherDetail::g_interrupt_in_use)
    {
        return false;
    }

    if (!InterruptWatcherDetail::ensureInterruptPipeLocked())
    {
        return false;
    }
    InterruptWatcherDetail::drainInterruptPipeLocked();
    InterruptWatcherDetail::g_interrupt_armed.store(true,
                                                    std::memory_order_release);

    auto saved = std::make_unique<SavedSignals>();
    struct sigaction action{};
    action.sa_handler = &InterruptWatcherDetail::posixInterruptSignalHandler;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;

    if (::sigaction(SIGINT, &action, &saved->m_sigint) != 0)
    {
        InterruptWatcherDetail::g_interrupt_armed.store(
            false, std::memory_order_release);
        return false;
    }
    if (::sigaction(SIGTERM, &action, &saved->m_sigterm) != 0)
    {
        ::sigaction(SIGINT, &saved->m_sigint, nullptr);
        InterruptWatcherDetail::g_interrupt_armed.store(
            false, std::memory_order_release);
        return false;
    }

    InterruptWatcherDetail::g_interrupt_in_use = true;
    m_saved_signals = std::move(saved);
    m_notifier = new QSocketNotifier(InterruptWatcherDetail::g_pipe_read_fd,
                                     QSocketNotifier::Read, this);
    connect(m_notifier, &QSocketNotifier::activated, this,
            &InterruptWatcher::onPipeReadable);
    m_installed = true;
    return true;
#else
    {
        QMutexLocker locker(&InterruptWatcherDetail::g_win_interrupt_mutex);
        if (InterruptWatcherDetail::g_win_interrupt_target)
        {
            return false;
        }
        InterruptWatcherDetail::g_win_interrupt_target = this;
    }
    if (!SetConsoleCtrlHandler(&InterruptWatcherDetail::winConsoleCtrlHandler,
                               TRUE))
    {
        QMutexLocker locker(&InterruptWatcherDetail::g_win_interrupt_mutex);
        if (InterruptWatcherDetail::g_win_interrupt_target == this)
        {
            InterruptWatcherDetail::g_win_interrupt_target = nullptr;
        }
        return false;
    }
    m_installed = true;
    return true;
#endif
}

void InterruptWatcher::uninstall()
{
    if (!m_installed)
    {
        return;
    }
    m_installed = false;

#ifndef Q_OS_WIN
    QMutexLocker locker(&InterruptWatcherDetail::g_interrupt_mutex);
    if (m_saved_signals)
    {
        ::sigaction(SIGINT, &m_saved_signals->m_sigint, nullptr);
        ::sigaction(SIGTERM, &m_saved_signals->m_sigterm, nullptr);
        m_saved_signals.reset();
    }
    InterruptWatcherDetail::g_interrupt_armed.store(false,
                                                    std::memory_order_release);
    if (m_notifier)
    {
        m_notifier->setEnabled(false);
        delete m_notifier;
        m_notifier = nullptr;
    }
    InterruptWatcherDetail::drainInterruptPipeLocked();
    InterruptWatcherDetail::g_interrupt_in_use = false;
#else
    SetConsoleCtrlHandler(&InterruptWatcherDetail::winConsoleCtrlHandler,
                          FALSE);
    QMutexLocker locker(&InterruptWatcherDetail::g_win_interrupt_mutex);
    if (InterruptWatcherDetail::g_win_interrupt_target == this)
    {
        InterruptWatcherDetail::g_win_interrupt_target = nullptr;
    }
#endif
}

void InterruptWatcher::setOneShot(bool one_shot) noexcept
{
    m_one_shot = one_shot;
}

#ifndef Q_OS_WIN
void InterruptWatcher::onPipeReadable()
{
    if (!m_installed)
    {
        return;
    }
    if (m_one_shot)
    {
        if (m_notifier)
        {
            m_notifier->setEnabled(false);
        }
        uninstall();
        Q_EMIT interrupted();
        return;
    }
    // In repeating (!m_one_shot) mode, read exactly one byte per event-loop
    // turn so back-to-back signals (e.g. rapid double Ctrl+C graceful stop ->
    // force kill) are delivered as distinct interrupted() emissions.
    unsigned char byte = 0;
    ssize_t n = 0;
    do
    {
        n = ::read(InterruptWatcherDetail::g_pipe_read_fd, &byte, 1);
    } while (n == -1 && errno == EINTR);
    if (n > 0)
    {
        Q_EMIT interrupted();
    }
}
#else
void InterruptWatcher::onWinCtrlEvent()
{
    if (!m_installed)
    {
        return;
    }
    if (m_one_shot)
    {
        uninstall();
    }
    Q_EMIT interrupted();
}
#endif

}  // namespace Cli
