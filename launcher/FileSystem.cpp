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

#include "FileSystem.h"

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QStandardPaths>
#include <QStringList>
#include <QTextStream>

#include <limits>
#include <system_error>
#include <vector>

#if defined Q_OS_WIN32
#include <objbase.h>
#include <objidl.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <sys/utime.h>
#include <windows.h>
#include <winnls.h>
#include <string>
#else
#include <utime.h>
#endif

// Snippet from
// https://github.com/gulrak/filesystem#using-it-as-single-file-header

#ifdef __APPLE__
#include <Availability.h>  // for deployment target to support pre-catalina targets without std::fs
#endif                     // __APPLE__

#include <filesystem>
namespace fs = std::filesystem;

#if defined Q_OS_WIN32

std::wstring toStdString(QString s)
{
    return s.toStdWString();
}

#else

std::string toStdString(QString s)
{
    return s.toStdString();
}

#endif

namespace FS
{

void ensureExists(const QDir& dir)
{
    if (!QDir().mkpath(dir.absolutePath()))
    {
        throw FileSystemException("Unable to create folder " + dir.dirName() +
                                  " (" + dir.absolutePath() + ")");
    }
}

void write(const QString& filename, const QByteArray& data)
{
    ensureExists(QFileInfo(filename).dir());
    QSaveFile file(filename);
    if (!file.open(QSaveFile::WriteOnly))
    {
        throw FileSystemException("Couldn't open " + filename +
                                  " for writing: " + file.errorString());
    }
    if (data.size() != file.write(data))
    {
        throw FileSystemException("Error writing data to " + filename + ": " +
                                  file.errorString());
    }
    if (!file.commit())
    {
        throw FileSystemException("Error while committing data to " + filename +
                                  ": " + file.errorString());
    }
}

QByteArray read(const QString& filename)
{
    QFile file(filename);
    if (!file.open(QFile::ReadOnly))
    {
        throw FileSystemException("Unable to open " + filename +
                                  " for reading: " + file.errorString());
    }
    const qint64 size = file.size();
    if (size > (std::numeric_limits<int>::max)())
    {
        throw FileSystemException("Unable to read " + filename +
                                  ": the file is too large");
    }
    QByteArray data(int(size), 0);
    const qint64 ret = file.read(data.data(), size);
    if (ret == -1 || ret != size)
    {
        throw FileSystemException("Error reading data from " + filename + ": " +
                                  file.errorString());
    }
    return data;
}

bool updateTimestamp(const QString& filename)
{
#ifdef Q_OS_WIN32
    std::wstring filename_utf_16 = filename.toStdWString();
    return (_wutime64(filename_utf_16.c_str(), nullptr) == 0);
#else
    QByteArray filenameBA = QFile::encodeName(filename);
    return (utime(filenameBA.data(), nullptr) == 0);
#endif
}

bool ensureFilePathExists(QString filenamepath)
{
    QFileInfo a(filenamepath);
    QDir dir;
    QString ensuredPath = a.path();
    bool success = dir.mkpath(ensuredPath);
    return success;
}

bool ensureFolderPathExists(const QFileInfo folderPath)
{
    QDir dir;
    QString ensuredPath = folderPath.filePath();
    bool success = dir.mkpath(ensuredPath);
    return success;
}

bool ensureFolderPathExists(const QString folderPathName)
{
    return ensureFolderPathExists(QFileInfo(folderPathName));
}

namespace
{
void testAndCopy(fs::copy_options options, std::error_code& error,
                 const QString& source, const QString& target)
{
    if (ensureFilePathExists(target))
    {
        fs::copy(toStdString(source), toStdString(target), options, error);
    }
    else
    {
        // mkpath failed which means the destination directory doesn't
        // exist.
        error = std::make_error_code(std::errc::no_such_file_or_directory);
    }

    if (error)
    {
        qWarning() << "Failed to copy files:"
                   << QString::fromStdString(error.message());
        qDebug() << "Source file:" << source;
        qDebug() << "Destination file:" << target;
    }
}

QString toQString(const fs::path& path)
{
    return QString::fromStdU16String(path.u16string());
}
}  // namespace

bool copy::run(const QString& offset)
{
    using copy_opts = fs::copy_options;

// NOTE always deep copy on windows. the alternatives are too messy.
#if defined Q_OS_WIN32
    m_followSymlinks = true;
#endif

    auto src = PathCombine(m_src.absolutePath(), offset);
    auto dst = PathCombine(m_dst.absolutePath(), offset);

    bool ok = true;

    fs::copy_options opt = copy_opts::none;

    // The default behavior is to follow symlinks
    if (!m_followSymlinks)
    {
        opt |= copy_opts::copy_symlinks;
    }

    // We can't use copy_opts::recursive because we need to take into account
    // the blacklisted paths, so we iterate over the source directory, and if
    // there's no blacklist match, we copy the entry.
    if (QFileInfo root_info(src);
        root_info.isDir() && (!root_info.isSymLink() || m_followSymlinks))
    {
        QDir src_dir(src);
        if (!ensureFolderPathExists(dst))
        {
            qWarning() << "Failed to create directory:" << dst;
            ok = false;
        }

        QDirIterator::IteratorFlags it_flags = QDirIterator::Subdirectories;
        if (m_followSymlinks)
        {
            it_flags |= QDirIterator::FollowSymlinks;
        }

        QDirIterator source_it(
            src,
            QDir::Filter::Files | QDir::Filter::Dirs |
                QDir::Filter::NoDotAndDotDot | QDir::Filter::Hidden,
            it_flags);

        while (source_it.hasNext())
        {
            auto src_path = source_it.next();
            auto src_info = source_it.fileInfo();
            auto relative_path = src_dir.relativeFilePath(src_path);

            auto dst_path = PathCombine(dst, relative_path);

            if (m_blacklist && m_blacklist->matches(relative_path))
            {
                qDebug() << "Attempted to copy blacklisted file:";
                qDebug() << "Source file:" << src_path;
                qDebug() << "Destination file:" << dst_path;
                continue;
            }

            if (src_info.isDir() && (!src_info.isSymLink() || m_followSymlinks))
            {
                if (!ensureFolderPathExists(dst_path))
                {
                    qWarning() << "Failed to create directory:" << dst_path;
                    ok = false;
                }
                continue;
            }

            std::error_code err{};
            testAndCopy(opt, err, src_path, dst_path);
            if (err)
            {
                ok = false;
            }
        }
    }
    else
    {  // src could be a file or a directory symlink (when not following).
        if (m_blacklist && m_blacklist->matches(src))
        {
            qDebug() << "Attempted to copy blacklisted file:";
            qDebug() << "Source file:" << src;
            qDebug() << "Destination file:" << dst;
        }
        else
        {
            std::error_code err{};
            testAndCopy(opt, err, src, dst);
            if (err)
            {
                ok = false;
            }
        }
    }

    return ok;
}

#if defined Q_OS_WIN32
namespace
{
bool isNameSurrogateReparsePoint(const std::wstring& nativePath)
{
    HANDLE handle = CreateFileW(
        nativePath.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
        OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (handle == INVALID_HANDLE_VALUE)
    {
        return true;
    }

    FILE_ATTRIBUTE_TAG_INFO info{};
    const BOOL ok = GetFileInformationByHandleEx(handle, FileAttributeTagInfo,
                                                 &info, sizeof(info));
    CloseHandle(handle);
    if (!ok)
    {
        return true;
    }

    return (info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
           IsReparseTagNameSurrogate(info.ReparseTag);
}

bool deletePathNoFollow(const QString& path)
{
    const auto nativePath = QDir::toNativeSeparators(path).toStdWString();
    const DWORD attrs = GetFileAttributesW(nativePath.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
    {
        const DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        {
            return true;
        }
        qWarning() << "Failed to remove" << path << "- error" << error;
        return false;
    }

    const bool isSurrogate = (attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0 &&
                             isNameSurrogateReparsePoint(nativePath);

    bool ok = true;
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) && !isSurrogate)
    {
        const auto entries = QDir(path).entryInfoList(
            QDir::NoDotAndDotDot | QDir::System | QDir::Hidden | QDir::AllDirs |
            QDir::Files);
        for (const auto& entry : entries)
        {
            ok &= deletePathNoFollow(entry.absoluteFilePath());
        }
    }

    if ((attrs & FILE_ATTRIBUTE_READONLY) && !isSurrogate)
    {
        SetFileAttributesW(nativePath.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
    }

    const BOOL removed = (attrs & FILE_ATTRIBUTE_DIRECTORY)
                             ? RemoveDirectoryW(nativePath.c_str())
                             : DeleteFileW(nativePath.c_str());
    if (!removed)
    {
        qWarning() << "Failed to remove" << path << "- error" << GetLastError();
        ok = false;
    }
    return ok;
}
}  // namespace
#endif

bool deletePath(QString path)
{
#if defined Q_OS_WIN32
    return deletePathNoFollow(path);
#else
    std::error_code err;

    fs::remove_all(toStdString(path), err);

    if (err)
    {
        qWarning() << "Failed to remove files:"
                   << QString::fromStdString(err.message());
    }

    return err.value() == 0;
#endif
}

bool trash(QString path, QString* pathInTrash = nullptr)
{
    return QFile::moveToTrash(path, pathInTrash);
}

QString PathCombine(const QString& path1, const QString& path2)
{
    if (!path1.size())
    {
        return path2;
    }
    if (!path2.size())
    {
        return path1;
    }
    return QDir::cleanPath(path1 + QDir::separator() + path2);
}

QString PathCombine(const QString& path1, const QString& path2,
                    const QString& path3)
{
    return PathCombine(PathCombine(path1, path2), path3);
}

QString PathCombine(const QString& path1, const QString& path2,
                    const QString& path3, const QString& path4)
{
    return PathCombine(PathCombine(path1, path2, path3), path4);
}

bool isSafeRelativePath(const QString& path)
{
    if (path.isEmpty() || QDir::isAbsolutePath(path))
    {
        return false;
    }

    const QString normalized = QDir::fromNativeSeparators(path);
    if (normalized.startsWith('/') || normalized.startsWith('\\'))
    {
        return false;
    }
    if (normalized.size() >= 2 && normalized[1] == ':')
    {
        return false;
    }

    const auto segments = normalized.split('/');
    for (auto segment : segments)
    {
        while (segment.endsWith(' '))
        {
            segment.chop(1);
        }
        if (segment.size() >= 2 && segment.count('.') == segment.size())
        {
            return false;
        }
    }
    return true;
}

QString AbsolutePath(QString path)
{
    return QFileInfo(path).absolutePath();
}

QString ResolveExecutable(QString path)
{
    if (path.isEmpty())
    {
        return QString();
    }
    path = QDir::fromNativeSeparators(path);
    if (!path.contains('/'))
    {
        path = QStandardPaths::findExecutable(path);
    }
    QFileInfo pathInfo(path);
    if (!pathInfo.exists() || !pathInfo.isExecutable())
    {
        return QString();
    }
    return pathInfo.absoluteFilePath();
}

/**
 * Normalize path
 *
 * Any paths inside the current folder will be normalized to relative paths (to
 * current) Other paths will be made absolute
 */
QString NormalizePath(QString path)
{
    QDir a = QDir::currentPath();
    QString currentAbsolute = QDir::cleanPath(a.absolutePath());

    QDir b(path);
    QString newAbsolute = QDir::cleanPath(b.absolutePath());

#ifdef Q_OS_WIN
    constexpr Qt::CaseSensitivity cs = Qt::CaseInsensitive;
#else
    constexpr Qt::CaseSensitivity cs = Qt::CaseSensitive;
#endif
    const QString currentPrefix = currentAbsolute.endsWith('/')
                                      ? currentAbsolute
                                      : currentAbsolute + '/';

    if (newAbsolute.compare(currentAbsolute, cs) == 0 ||
        newAbsolute.startsWith(currentPrefix, cs))
    {
        return a.relativeFilePath(newAbsolute);
    }
    else
    {
        return newAbsolute;
    }
}

QString badFilenameChars = "\"\\/?<>:;*|!+\r\n";

QString RemoveInvalidFilenameChars(QString string, QChar replaceWith)
{
    for (int i = 0; i < string.length(); i++)
    {
        if (badFilenameChars.contains(string[i]))
        {
            string[i] = replaceWith;
        }
    }
    return string;
}

QString DirNameFromString(QString string, QString inDir)
{
    int num = 0;
    QString baseName = RemoveInvalidFilenameChars(string, '-');
    QString dirName;
    do
    {
        if (num == 0)
        {
            dirName = baseName;
        }
        else
        {
            dirName = baseName + "(" + QString::number(num) + ")";
        }

        // If it's over 9000
        if (num > 9000)
        {
            return "";
        }
        num++;
    } while (QFileInfo(PathCombine(inDir, dirName)).exists());
    return dirName;
}

// Does the folder path contain any '!'? If yes, return true, otherwise false.
// (This is a problem for Java)
bool checkProblemticPathJava(QDir folder)
{
    QString pathfoldername = folder.absolutePath();
    return pathfoldername.contains("!", Qt::CaseInsensitive);
}

QString getDesktopDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
}

// Cross-platform Shortcut creation
bool createShortCut(QString location, QString dest, QStringList args,
                    QString name, QString icon)
{
#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
    location = PathCombine(location, name + ".desktop");

    QFile f(location);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QTextStream stream(&f);

    QString argstring;
    if (!args.empty())
        argstring = " '" + args.join("' '") + "'";

    stream << "[Desktop Entry]"
           << "\n";
    stream << "Type=Application"
           << "\n";
    stream << "TryExec=" << dest.toLocal8Bit() << "\n";
    stream << "Exec=" << dest.toLocal8Bit() << argstring.toLocal8Bit() << "\n";
    stream << "Name=" << name.toLocal8Bit() << "\n";
    stream << "Icon=" << icon.toLocal8Bit() << "\n";

    stream.flush();
    f.close();

    f.setPermissions(f.permissions() | QFileDevice::ExeOwner |
                     QFileDevice::ExeGroup | QFileDevice::ExeOther);

    return true;
#else
    Q_UNUSED(location);
    Q_UNUSED(dest);
    Q_UNUSED(args);
    Q_UNUSED(name);
    Q_UNUSED(icon);
    qWarning("Desktop Shortcuts not supported on your platform!");
    return false;
#endif
}

bool mergeFolders(QString dstpath, QString srcpath)
{
    bool ok = true;
    std::error_code ec;
    fs::path fullSrcPath = toStdString(srcpath);
    fs::path fullDstPath = toStdString(dstpath);

    fs::create_directories(fullDstPath, ec);
    if (ec)
    {
        qCritical() << "Failed to create destination directory" << dstpath
                    << ":" << QString::fromStdString(ec.message());
        return false;
    }

    std::vector<fs::directory_entry> entries;
    for (fs::recursive_directory_iterator it(fullSrcPath, ec), end;
         !ec && it != end; it.increment(ec))
    {
        entries.push_back(*it);
    }
    if (ec)
    {
        qCritical() << "Failed to go through" << srcpath << ":"
                    << QString::fromStdString(ec.message());
        return false;
    }

    for (const auto& entry : entries)
    {
        std::error_code entry_ec;
        fs::path childDst =
            fullDstPath / entry.path().lexically_relative(fullSrcPath);
        const auto dstStatus = fs::symlink_status(childDst, entry_ec);
        if (dstStatus.type() == fs::file_type::not_found)
        {
            entry_ec.clear();
        }

        if (!entry_ec && entry.is_symlink(entry_ec))
        {
            fs::create_directories(childDst.parent_path(), entry_ec);
            if (!entry_ec && fs::exists(dstStatus))
            {
                if (fs::is_directory(dstStatus))
                {
                    fs::remove_all(childDst, entry_ec);
                }
                else
                {
                    fs::remove(childDst, entry_ec);
                }
            }
            if (!entry_ec)
            {
                fs::rename(entry.path(), childDst, entry_ec);
                if (entry_ec)
                {
                    entry_ec.clear();
                    fs::copy_symlink(entry.path(), childDst, entry_ec);
                }
            }
        }
        else if (!entry_ec && entry.is_directory(entry_ec))
        {
            if (!entry_ec && fs::exists(dstStatus) &&
                !fs::is_directory(dstStatus))
            {
                fs::remove(childDst, entry_ec);
            }
            if (!entry_ec && !fs::is_directory(dstStatus))
            {
                fs::create_directories(childDst, entry_ec);
            }
        }
        else if (!entry_ec && entry.is_regular_file(entry_ec))
        {
            fs::create_directories(childDst.parent_path(), entry_ec);
            if (!entry_ec && fs::exists(dstStatus))
            {
                if (fs::is_directory(dstStatus))
                {
                    fs::remove_all(childDst, entry_ec);
                }
                else
                {
                    fs::remove(childDst, entry_ec);
                }
            }
            if (!entry_ec)
            {
                fs::rename(entry.path(), childDst, entry_ec);
                if (entry_ec)
                {
                    entry_ec.clear();
                    fs::copy_file(entry.path(), childDst,
                                  fs::copy_options::overwrite_existing,
                                  entry_ec);
                }
            }
        }
        if (entry_ec)
        {
            qCritical() << QString(
                               "File copy failed with: %1. File was %2 -> %3")
                               .arg(QString::fromStdString(entry_ec.message()),
                                    toQString(entry.path()),
                                    toQString(childDst));
            ok = false;
        }
    }

    return ok;
}

}  // namespace FS
