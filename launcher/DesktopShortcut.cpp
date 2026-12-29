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
 */

#include "DesktopShortcut.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QObject>
#include <QTextStream>

#include "BuildConfig.h"
#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"

#if defined(Q_OS_WIN)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shobjidl.h>
#endif

using namespace Qt::StringLiterals;

namespace DesktopShortcut
{

namespace
{
#if defined(Q_OS_WIN)
// https://stackoverflow.com/a/63443879
HRESULT createWindowsLink(const LPCWSTR target, const LPCWSTR shortcut,
                          const LPCWSTR description, const LPCWSTR arguments)
{
    const HRESULT co_init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool should_uninit = SUCCEEDED(co_init);
    if (FAILED(co_init) && co_init != RPC_E_CHANGED_MODE)
    {
        return co_init;
    }

    IShellLinkW* shell_link = nullptr;
    HRESULT result = CoCreateInstance(CLSID_ShellLink, nullptr,
                                      CLSCTX_INPROC_SERVER, IID_IShellLinkW,
                                      IID_PPV_ARGS_Helper(&shell_link));
    if (SUCCEEDED(result))
    {
        IPersistFile* persist_file = nullptr;
        shell_link->SetPath(target);
        shell_link->SetArguments(arguments);
        shell_link->SetDescription(description);

        result = shell_link->QueryInterface(
            IID_IPersistFile, IID_PPV_ARGS_Helper(&persist_file));
        if (SUCCEEDED(result))
        {
            result = persist_file->Save(shortcut, TRUE);
            persist_file->Release();
        }
        shell_link->Release();
    }
    if (should_uninit)
    {
        CoUninitialize();
    }
    return result;
}

QString quoteWindowsCommandLineArg(QString arg)
{
    arg.replace(u'\r', u' ');
    arg.replace(u'\n', u' ');
    QString out;
    out.reserve(arg.size() + 4);
    out.append(u'"');
    qsizetype pending_backslashes = 0;
    for (const QChar ch : arg)
    {
        if (ch == u'\\')
        {
            ++pending_backslashes;
            continue;
        }
        if (ch == u'"')
        {
            out.append(QString(pending_backslashes * 2 + 1, u'\\'));
            out.append(u'"');
            pending_backslashes = 0;
            continue;
        }
        if (pending_backslashes > 0)
        {
            out.append(QString(pending_backslashes, u'\\'));
            pending_backslashes = 0;
        }
        out.append(ch);
    }
    if (pending_backslashes > 0)
    {
        out.append(QString(pending_backslashes * 2, u'\\'));
    }
    out.append(u'"');
    return out;
}
#endif

QString sanitizeShortcutStem(QStringView raw, const QString& fallback)
{
    QString stem = FS::removeInvalidFilenameChars(raw);
    stem.replace(".."_L1, "_"_L1);
    if (stem.isEmpty())
    {
        return fallback;
    }
    return stem;
}
}  // namespace

QString quoteDesktopExecArg(QString arg)
{
    arg.replace(u'\r', u' ');
    arg.replace(u'\n', u' ');
    arg.replace(u'\\', u"\\\\\\\\"_s);
    arg.replace(u'"', u"\\\\\""_s);
    arg.replace(u'`', u"\\\\`"_s);
    arg.replace(u'$', u"\\\\$"_s);
    arg.replace(u'%', u"%%"_s);
    return u"\""_s + arg + u"\""_s;
}

Result<QString> create(const MinecraftInstance& instance,
                       const Options& options)
{
#if defined(Q_OS_MACOS)
    Q_UNUSED(instance);
    Q_UNUSED(options);
    return Unexpected(
        QObject::tr("Creating desktop shortcuts is not supported on macOS."));
#else
    const QString desktop = options.directory.isEmpty() ? FS::getDesktopDir()
                                                        : options.directory;
    if (desktop.isEmpty())
    {
        return Unexpected(
            QObject::tr("Could not determine the desktop directory."));
    }
    const QFileInfo desktop_info(desktop);
    if (!desktop_info.exists() || !desktop_info.isDir())
    {
        return Unexpected(
            QObject::tr("Target directory '%1' does not exist.").arg(desktop));
    }

    const QString executable_path =
        options.executable_path.isEmpty()
            ? QCoreApplication::applicationFilePath()
            : options.executable_path;
    if (!options.is_flatpak && executable_path.isEmpty())
    {
        return Unexpected(
            QObject::tr("Could not determine the launcher executable path."));
    }

    const QString instance_id = instance.id();
    const QString name = instance.name();
    const QString safe_name = sanitizeShortcutStem(name, u"Instance"_s);

#if defined(Q_OS_WIN)
    const QString shortcut_stem = sanitizeShortcutStem(
        QObject::tr("Launch %1").arg(safe_name), u"Launch %1"_s.arg(safe_name));
    const QString filename = shortcut_stem + u".lnk"_s;
    if (!FS::isSafeFileName(filename))
    {
        return Unexpected(
            QObject::tr("Could not construct a safe shortcut file name."));
    }
    const QString shortcut_path =
        QDir::toNativeSeparators(FS::pathCombine(desktop, filename));
    const std::wstring target_w =
        QDir::toNativeSeparators(executable_path).toStdWString();
    const std::wstring shortcut_w = shortcut_path.toStdWString();
    const std::wstring description_w =
        QObject::tr("Launch instance %1").arg(name).toStdWString();
    QString arguments;
    if (!options.data_dir.isEmpty())
    {
        arguments = u"-d %1 "_s.arg(quoteWindowsCommandLineArg(
            QDir::toNativeSeparators(options.data_dir)));
    }
    arguments += u"-l %1"_s.arg(quoteWindowsCommandLineArg(instance_id));
    const std::wstring arguments_w = arguments.toStdWString();
    const HRESULT hr = createWindowsLink(target_w.c_str(), shortcut_w.c_str(),
                                         description_w.c_str(),
                                         arguments_w.c_str());
    if (FAILED(hr))
    {
        return Unexpected(
            QObject::tr("Failed to create desktop shortcut '%1' (0x%2).")
                .arg(shortcut_path,
                     QString::number(static_cast<unsigned long>(hr), 16)));
    }
    return shortcut_path;
#else
    const QString safe_instance_id =
        sanitizeShortcutStem(instance_id, safe_name);
    const QString filename = u"Launch %1.desktop"_s.arg(safe_instance_id);
    if (!FS::isSafeFileName(filename))
    {
        return Unexpected(
            QObject::tr("Could not construct a safe shortcut file name."));
    }
    const QString exec_command =
        options.is_flatpak ? u"flatpak run org.polymc.PolyMC"_s
                           : quoteDesktopExecArg(executable_path);
    QString desktop_name = name;
    desktop_name.replace(u'\r', u' ').replace(u'\n', u' ');
    QString icon_name = BuildConfig.LAUNCHER_DESKTOPFILENAME;
    if (icon_name.endsWith(".desktop"_L1))
    {
        icon_name.chop(8);
    }

    const QString shortcut_path = FS::pathCombine(desktop, filename);
    QFile shortcut_file(shortcut_path);
    if (!shortcut_file.open(QFile::WriteOnly | QFile::Truncate))
    {
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, shortcut_file.errorString()));
    }

    QTextStream out(&shortcut_file);
    out << "[Desktop Entry]\n"
        << "Type=Application\n"
        << "Name=" << desktop_name << "\n"
        << "Icon=" << icon_name << "\n"
        << "Exec=" << exec_command;
    if (!options.data_dir.isEmpty())
    {
        out << " -d " << quoteDesktopExecArg(options.data_dir);
    }
    out << " -l " << quoteDesktopExecArg(instance_id) << " %U\n"
        << "Terminal=false\n";
    out.flush();
    const bool write_ok = (out.status() == QTextStream::Ok) &&
                          (shortcut_file.error() == QFileDevice::NoError);
    if (write_ok)
    {
        shortcut_file.setPermissions(shortcut_file.permissions() |
                                     QFileDevice::ExeOwner);
    }
    shortcut_file.close();
    if (!write_ok)
    {
        return Unexpected(
            QObject::tr("Failed to write desktop shortcut '%1': %2")
                .arg(shortcut_path, shortcut_file.errorString()));
    }
    return shortcut_path;
#endif
#endif
}

}  // namespace DesktopShortcut
