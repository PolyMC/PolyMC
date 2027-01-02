#include "InstanceTask.h"
#include "Logging.h"

#include <QAbstractButton>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <utility>

#include "FileSystem.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/mod/Resource.h"
#include "modplatform/helpers/ModpackMetadata.h"
#include "ui/dialogs/CustomMessageBox.h"

using namespace Qt::StringLiterals;

InstanceNameChange askForChangingInstanceName(QWidget* parent,
                                              const QString& previous,
                                              const QString& updated)
{
    auto* dialog = CustomMessageBox::selectable(
        parent, QObject::tr("Change instance name"),
        QObject::tr("The instance's name seems to include the old version. "
                    "Would you like to update it?\n\n"
                    "Old name: %1\n"
                    "New name: %2")
            .arg(previous, updated),
        QMessageBox::Question, QMessageBox::No | QMessageBox::Yes);
    const auto result = dialog->exec();

    if (result == QMessageBox::Yes)
    {
        return InstanceNameChange::ShouldChange;
    }
    return InstanceNameChange::ShouldKeep;
}

QString InstanceName::name() const
{
    if (!m_modified_name.isEmpty())
    {
        return modifiedName();
    }
    if (!m_original_version.isEmpty())
    {
        return u"%1 %2"_s.arg(m_original_name, m_original_version);
    }
    return m_original_name;
}

QString InstanceName::originalName() const
{
    return m_original_name;
}

QString InstanceName::modifiedName() const
{
    if (!m_modified_name.isEmpty())
    {
        return m_modified_name;
    }
    return m_original_name;
}

QString InstanceName::version() const
{
    return m_original_version;
}

void InstanceName::setName(const InstanceName& other)
{
    m_original_name = other.m_original_name;
    m_original_version = other.m_original_version;
    m_modified_name = other.m_modified_name;
}

InstanceTask::InstanceTask() : Task(), InstanceName()
{
}

QString InstanceTask::gameDirName(const MinecraftInstance* instance,
                                  QStringView default_name)
{
    if (instance)
    {
        const QString name = QFileInfo(instance->gameRoot()).fileName();
        if (!name.isEmpty())
        {
            return name;
        }
    }
    return default_name.toString();
}

void InstanceTask::copyInstanceConfig(const MinecraftInstance* instance,
                                      const QString& staging_path)
{
    if (!instance)
    {
        return;
    }
    const QString src =
        FS::pathCombine(instance->instanceRoot(), u"instance.cfg"_s);
    if (!QFile::exists(src))
    {
        return;
    }
    const QString dst = FS::pathCombine(staging_path, u"instance.cfg"_s);
    QFile::remove(dst);
    QFile::copy(src, dst);
}

bool InstanceTask::hasPackFile(const QString& game_root,
                               QStringView relative_path)
{
    if (const auto resolved = FS::resolvePathInside(game_root, relative_path);
        resolved && QFileInfo::exists(*resolved))
    {
        return true;
    }
    const QString alternate = Resource::toggleDisabledSuffix(relative_path);
    const auto resolved = FS::resolvePathInside(game_root, alternate);
    return resolved && QFileInfo::exists(*resolved);
}

bool InstanceTask::isProtectedWorldPath(const QString& game_root,
                                        const QString& path)
{
    if (game_root.isEmpty() || path.isEmpty())
    {
        return false;
    }
    return FS::isPathInside(FS::pathCombine(game_root, u"saves"_s), path, true);
}

void InstanceTask::schedulePackFileRemoval(const QString& base_root,
                                           QStringView relative_path,
                                           QStringList& out,
                                           const QString& game_root)
{
    if (relative_path.isEmpty())
    {
        return;
    }

    const QString& effective_game_root =
        game_root.isEmpty() ? base_root : game_root;
    const QString alternate = Resource::toggleDisabledSuffix(relative_path);
    for (const QStringView candidate : {relative_path, QStringView(alternate)})
    {
        const auto resolved = FS::resolvePathInside(base_root, candidate);
        if (!resolved)
        {
            qCWarning(lcLauncher)
                << "Refusing to schedule unsafe path for removal:" << candidate;
            continue;
        }
        if (isProtectedWorldPath(effective_game_root, *resolved))
        {
            qCDebug(lcLauncher)
                << "Preserving world path from removal:" << candidate;
            continue;
        }
        if (QFileInfo::exists(*resolved))
        {
            qCDebug(lcLauncher) << "Scheduling" << candidate << "for removal";
            out.append(*resolved);
        }
    }
}

InstanceTask::ExistingInstanceAction InstanceTask::promptExistingInstanceUpdate(
    QWidget* parent, const QString& versionname) const
{
    const QString message =
        versionname.isEmpty()
            ? tr("One or more of your instances are from this same modpack. Do "
                 "you want to create a separate instance, or update the "
                 "existing one?\n\nNOTE: Make sure you made a backup of your "
                 "important instance data before updating, as worlds can be "
                 "corrupted and some configuration may be lost (due to pack "
                 "overrides).")
            : tr("One or more of your instances are from this same modpack "
                 "(version %1). Do you want to create a separate instance, or "
                 "update the existing one?\n\nNOTE: Make sure you made a "
                 "backup of your important instance data before updating, as "
                 "worlds can be corrupted and some configuration may be lost "
                 "(due to pack overrides).")
                  .arg(versionname);

    auto* info = CustomMessageBox::selectable(
        parent, tr("Similar modpack was found!"), message,
        QMessageBox::Information, QMessageBox::Cancel);
    QPushButton* update_button = info->addButton(tr("Update existing instance"),
                                                 QMessageBox::AcceptRole);
    QPushButton* create_button =
        info->addButton(tr("Create new instance"), QMessageBox::ResetRole);
    info->setDefaultButton(update_button);
    info->exec();

    if (info->clickedButton() == update_button)
    {
        return ExistingInstanceAction::UpdateExisting;
    }
    if (info->clickedButton() == create_button)
    {
        return ExistingInstanceAction::CreateNew;
    }
    return ExistingInstanceAction::Cancel;
}

bool InstanceTask::removeScheduledFiles(const QStringList& files)
{
    setAbortable(false);
    setStatus(tr("Removing old conflicting files"));
    setProgressFormat(QString());
    Q_EMIT details(QString());
    qCDebug(lcLauncher) << "Removing old files";

    // Removed mods, by mods folder, to remove their metadata too
    QMap<QString, QStringList> removed_mods;
    for (const auto& path : files)
    {
        const QFileInfo file(path);
        if (file.dir().dirName() == "mods"_L1)
        {
            removed_mods[file.absolutePath()].append(
                Resource::stripDisabledSuffix(file.fileName()));
        }

        if (!QFile::exists(path))
        {
            continue;
        }
        qCDebug(lcLauncher) << "Removing" << path;
        if (!QFile::remove(path))
        {
            qCCritical(lcLauncher)
                << "Couldn't remove the old conflicting files.";
            emitFailed(tr("Failed to remove old conflicting files."));
            return false;
        }
    }

    for (auto it = removed_mods.cbegin(); it != removed_mods.cend(); ++it)
    {
        ModpackMetadata::remove(QDir(it.key()), it.value());
    }
    return true;
}

#include "moc_InstanceTask.cpp"
