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
#include <utility>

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

static bool unzipNatives(QString source, QString targetFolder,
                         bool applyJnilibHack, bool nativeOpenAL,
                         bool nativeGLFW)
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
        auto lowercase = name.toLower();
        if (nativeGLFW && lowercase.contains(u"glfw"_s))
        {
            continue;
        }
        if (nativeOpenAL && lowercase.contains(u"openal"_s))
        {
            continue;
        }
        if (applyJnilibHack)
        {
            name = replaceSuffix(name, u".jnilib"_s, u".dylib"_s);
        }
        const bool is_dir_entry = name.endsWith(u'/');
        const auto resolved =
            FS::resolvePathInside(targetFolder, name, is_dir_entry);
        if (!resolved)
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                       << "as it tries to place itself outside of"
                       << targetFolder;
            continue;
        }
        QString absFilePath = *resolved;
        if (is_dir_entry && !absFilePath.endsWith(u'/'))
        {
            absFilePath.append(u'/');
        }
        QuaZipFileInfo64 info;
        if (!zip.getCurrentFileInfo(&info))
        {
            qCWarning(lcLaunch) << "Failed to read zip metadata for native" << name;
            return false;
        }
        if (info.isSymbolicLink())
        {
            qCWarning(lcLaunch) << "Skipping native" << name
                       << "as it is a symbolic link";
            continue;
        }
        if (!JlCompress::extractFile(&zip, u""_s, absFilePath))
        {
            return false;
        }
    } while (zip.goToNextFile());
    zip.close();
    if (zip.getZipError() != 0)
    {
        return false;
    }
    return true;
}

void ExtractNatives::executeTask()
{
    auto instance = m_parent->instance();
    std::shared_ptr<MinecraftInstance> minecraftInstance =
        std::dynamic_pointer_cast<MinecraftInstance>(instance);
    auto toExtract = minecraftInstance->getNativeJars();
    if (toExtract.isEmpty())
    {
        emitSucceeded();
        return;
    }
    auto settings = minecraftInstance->settings();
    bool nativeOpenAL = settings->get(u"UseNativeOpenAL"_s).toBool();
    bool nativeGLFW = settings->get(u"UseNativeGLFW"_s).toBool();

    auto outputPath = minecraftInstance->getNativePath();
    auto javaVersion = minecraftInstance->getJavaVersion();
    bool jniHackEnabled = javaVersion.major() >= 8;
    for (const auto& source : std::as_const(toExtract))
    {
        if (!unzipNatives(source, outputPath, jniHackEnabled, nativeOpenAL,
                          nativeGLFW))
        {
            const char* reason = QT_TR_NOOP(
                "Couldn't extract native jar '%1' to destination '%2'");
            Q_EMIT logLine(QString::fromUtf8(reason).arg(source, outputPath),
                         MessageLevel::Fatal);
            emitFailed(tr(reason).arg(source, outputPath));
            return;
        }
    }
    emitSucceeded();
}

void ExtractNatives::finalize()
{
    auto instance = m_parent->instance();
    QString target_dir = FS::pathCombine(instance->instanceRoot(), u"natives/"_s);
    FS::deletePath(target_dir);
}

#include "moc_ExtractNatives.cpp"
