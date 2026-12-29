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

#include <QLatin1StringView>
#include <QMetaType>

namespace Cli
{

enum class ExitCode : int
{
    Success = 0,
    GeneralFailure = 1,
    UsageError = 2,
    NotFound = 3,
    NetworkFailure = 4,
    LaunchFailure = 5,
    AuthFailure = 6,
    AlreadyRunning = 7,
    UserActionNeeded = 8,
};

[[nodiscard]] constexpr int toInt(ExitCode code) noexcept
{
    return static_cast<int>(code);
}

[[nodiscard]] constexpr QLatin1StringView exitCodeName(ExitCode code) noexcept
{
    switch (code)
    {
        case ExitCode::Success:
            return QLatin1StringView("ok");
        case ExitCode::GeneralFailure:
            return QLatin1StringView("general-failure");
        case ExitCode::UsageError:
            return QLatin1StringView("usage-error");
        case ExitCode::NotFound:
            return QLatin1StringView("not-found");
        case ExitCode::NetworkFailure:
            return QLatin1StringView("network-failure");
        case ExitCode::LaunchFailure:
            return QLatin1StringView("launch-failure");
        case ExitCode::AuthFailure:
            return QLatin1StringView("auth-failure");
        case ExitCode::AlreadyRunning:
            return QLatin1StringView("already-running");
        case ExitCode::UserActionNeeded:
            return QLatin1StringView("user-action-needed");
    }
    return QLatin1StringView("general-failure");
}

}  // namespace Cli

Q_DECLARE_METATYPE(Cli::ExitCode)
