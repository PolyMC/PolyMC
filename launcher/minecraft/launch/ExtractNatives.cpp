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

#include <quazip/quazip.h>
#include <quazip/quazipfileinfo.h>
#include <quazip/JlCompress.h>
#include "FileSystem.h"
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
                         bool jnihack, bool openal, bool glfw)
{
    QuaZip zip(source);
    if (!zip.open(QuaZip::mdUnzip))
    {
        return false;
    }
    if (!zip.goToFirstFile())
    {
        return false;
    }
    do
    {
        QString name = zip.getCurrentFileName();
        const auto lowercase = name.toLower();
        if (glfw && lowercase.contains(u"glfw"_s))
        {
            continue;
        }
        if (openal && lowercase.contains(u"openal"_s))
        {
            continue;
        }
        if (jnihack)
        {
            name = replaceSuffix(name, u".jnilib"_s, u".dylib"_s);
        }
        const bool is_dir_entry = name.endsWith(u'/');
        const auto resolved =
            FS::resolvePathInside(destination, name, is_dir_entry);
        if (!resolved)
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                                << "as it tries to place itself outside of"
                                << destination;
            continue;
        }
        QString absolute_file_path = *resolved;
        if (is_dir_entry && !absolute_file_path.endsWith(u'/'))
        {
            absolute_file_path.append(u'/');
        }
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info))
        {
            qCWarning(lcLaunch)
                << "Failed to read zip metadata for native" << name;
            return false;
        }
        if (info.isSymbolicLink())
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                                << "as it is a symbolic link";
            continue;
        }
        if (!JlCompress::extractFile(&zip, u""_s, absolute_file_path))
        {
            return false;
        }
    } while (zip.goToNextFile());
    zip.close();
    return zip.getZipError() == 0;
}

void ExtractNatives::executeTask()
{
    const auto instance = m_parent->instance();
    const std::shared_ptr<MinecraftInstance> minecraft_instance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);
    const auto native_jars = minecraft_instance->getNativeJars();
    if (native_jars.isEmpty())
    {
        emitSucceeded();
        return;
    }
    const auto settings = minecraft_instance->settings();
    const bool native_openal = settings->get(u"UseNativeOpenAL"_s).toBool();
    const bool native_glfw = settings->get(u"UseNativeGLFW"_s).toBool();

    const auto output_path = minecraft_instance->getNativePath();
    const auto java_version = minecraft_instance->getJavaVersion();
    const bool jni_hack_enabled = java_version.major() >= 8;
    for (const auto& source : native_jars)
    {
        if (!unzipNatives(source, output_path, jni_hack_enabled, native_openal,
                          native_glfw))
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
