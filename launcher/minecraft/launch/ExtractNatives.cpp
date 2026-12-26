/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "ExtractNatives.h"
#include "Logging.h"
#include <minecraft/MinecraftInstance.h>
#include <launch/LaunchTask.h>

#include "ArchiveReader.h"
#include "FileSystem.h"
#include "java/JavaVersion.h"
#include <QDir>
#include <QDebug>
#include <QString>
#include <memory>

using namespace Qt::StringLiterals;

#ifdef major
#undef major
#endif
#ifdef minor
#undef minor
#endif

static QString replaceSuffix(QString target, const QString& suffix,
                             const QString& replacement)
{
    if (!target.endsWith(suffix))
    {
        return target;
    }
    target.resize(target.length() - suffix.length());
    return target + replacement;
}

static bool unzipNatives(const QString& source, const QString& destination,
                         bool jnihack, bool openal, bool glfw, bool sdl)
{
    Archive::Reader reader;
    if (!reader.open(source, Archive::ReadMode::ZipOnly))
    {
        return false;
    }

    Archive::EntryInfo info;
    QString error;
    while (true)
    {
        const auto step = reader.nextEntry(info, &error);
        if (step == Archive::Reader::StepStatus::End)
        {
            break;
        }
        if (step == Archive::Reader::StepStatus::Error)
        {
            qCWarning(lcLaunch)
                << "Failed reading native jar" << source << ":" << error;
            return false;
        }

        QString name = info.m_name;
        if ((glfw && name.contains("glfw"_L1, Qt::CaseInsensitive)) ||
            (openal && name.contains("openal"_L1, Qt::CaseInsensitive)) ||
            (sdl && name.contains("sdl"_L1, Qt::CaseInsensitive)))
        {
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }
        if (jnihack)
        {
            name = replaceSuffix(name, u".jnilib"_s, u".dylib"_s);
        }
        const bool is_dir_entry = info.m_is_directory;
        const auto resolved =
            FS::resolvePathInside(destination, name, is_dir_entry);
        if (!resolved)
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                                << "as it tries to place itself outside of"
                                << destination;
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }
        if (info.m_is_symlink || info.m_is_hardlink)
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                                << "as it is a symbolic link";
            if (!reader.skipEntry())
            {
                return false;
            }
            continue;
        }
        QString absolute_file_path = *resolved;
        if (is_dir_entry)
        {
            if (!absolute_file_path.endsWith(u'/'))
            {
                absolute_file_path.append(u'/');
            }
            if (!FS::ensureFolderPathExists(absolute_file_path) ||
                !reader.skipEntry())
            {
                return false;
            }
        }
        else if (!reader.extractEntryToFile(absolute_file_path))
        {
            return false;
        }
    }
    return true;
}

void ExtractNatives::executeTask()
{
    const auto minecraft_instance = m_parent->instance();
    const auto native_jars = minecraft_instance->getNativeJars();
    if (native_jars.isEmpty())
    {
        emitSucceeded();
        return;
    }
    const auto settings = minecraft_instance->settings();
    const bool native_openal = settings->get(u"UseNativeOpenAL"_s).toBool();
    const bool native_glfw = settings->get(u"UseNativeGLFW"_s).toBool();
    const bool native_sdl = settings->get(u"UseNativeSDL"_s).toBool();

    const auto output_path = minecraft_instance->getNativePath();
    const auto java_version = minecraft_instance->getJavaVersion();
    const bool jni_hack_enabled = java_version.major() >= 8;
    for (const auto& source : native_jars)
    {
        if (!unzipNatives(source, output_path, jni_hack_enabled, native_openal,
                          native_glfw, native_sdl))
        {
            const char* reason = QT_TR_NOOP(
                "Couldn't extract native jar '%1' to destination '%2'");
            Q_EMIT logLine(QString::fromUtf8(reason).arg(source, output_path),
                           MessageLevel::Fatal);
            emitFailed(tr(reason).arg(source, output_path));
            return;
        }
    }
    emitSucceeded();
}

void ExtractNatives::finalize()
{
    const auto instance = m_parent->instance();
    const QString target_dir =
        FS::pathCombine(instance->instanceRoot(), u"natives/"_s);
    FS::deletePath(target_dir);
}

#include "moc_ExtractNatives.cpp"
