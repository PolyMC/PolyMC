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

#include "CliRuntime.h"
#include "Dispatch.h"

#include "BuildConfig.h"

#include <QCoreApplication>

namespace
{
void quietQtHandler(QtMsgType /*type*/, const QMessageLogContext& /*ctx*/,
                    const QString& /*msg*/)
{
}
}  // namespace

int main(int argc, char* argv[])
{
    qInstallMessageHandler(quietQtHandler);

    QCoreApplication app(argc, argv);
    app.setOrganizationName(QString::fromUtf8(BuildConfig.LAUNCHER_NAME));
    app.setApplicationName(QString::fromUtf8(BuildConfig.LAUNCHER_NAME));
    app.setApplicationVersion(QString::fromUtf8(BuildConfig.printableVersionString()));

    const QStringList all_args = app.arguments();
    const QStringList args =
        all_args.size() > 1 ? all_args.sliced(1) : QStringList();

    Cli::Runtime rt;
    return Cli::dispatch(rt, args);
}
