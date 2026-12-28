// SPDX-License-Identifier: GPL-3.0-only

#include "ShareInstanceDialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QtConcurrentRun>

#include "Application.h"
#include "FileSystem.h"
#include "icons/IconList.h"
#include "minecraft/PackProfile.h"
#include "modplatform/ModpackExportTask.h"
#include "p2p/InstancePackTask.h"
#include "p2p/ModpackShareManager.h"
#include "ui/dialogs/ProgressDialog.h"

using namespace Qt::StringLiterals;

namespace
{

enum class WorldsChoice
{
    None,
    All,
    Selected
};

// Slow with big worlds, because it adds up the size of their files
QList<World> loadShareableWorlds(const QString& folder)
{
    QList<World> worlds;
    const auto entries =
        QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const auto& entry : entries)
    {
        World world(entry);
        if (world.isValid())
        {
            worlds.append(world);
        }
    }
    return worlds;
}

}  // namespace

ShareInstanceDialog::ShareInstanceDialog(InstancePtr instance, QWidget* parent)
    : QDialog(parent), m_instance(std::move(instance))
{
    setWindowTitle(tr("Share Instance"));

    auto* layout = new QVBoxLayout(this);
    auto* form = new QFormLayout();
    layout->addLayout(form);

    m_name = new QLineEdit(m_instance->name(), this);
    m_name->setObjectName(u"nameEdit"_s);
    form->addRow(tr("&Name:"), m_name);

    m_availability = new QComboBox(this);
    m_availability->setObjectName(u"availabilityComboBox"_s);
    m_availability->addItem(tr("Until I stop sharing or close the launcher"),
                            false);
    m_availability->addItem(tr("Permanently, whenever the launcher is running"),
                            true);
    form->addRow(tr("&Availability:"), m_availability);

    // Enabled once the worlds are loaded, if there are any
    m_worlds_choice = new QComboBox(this);
    m_worlds_choice->setObjectName(u"worldsComboBox"_s);
    m_worlds_choice->addItem(tr("Loading..."),
                             QVariant::fromValue(WorldsChoice::None));
    m_worlds_choice->addItem(tr("Share all worlds"),
                             QVariant::fromValue(WorldsChoice::All));
    m_worlds_choice->addItem(tr("Choose worlds to share"),
                             QVariant::fromValue(WorldsChoice::Selected));
    m_worlds_choice->setEnabled(false);
    form->addRow(tr("&Worlds:"), m_worlds_choice);
    connect(m_worlds_choice, &QComboBox::currentIndexChanged, this,
            &ShareInstanceDialog::worldsChoiceChanged);

    m_worlds = new QTreeWidget(this);
    m_worlds->setObjectName(u"worldsTree"_s);
    m_worlds->setRootIsDecorated(false);
    m_worlds->setHeaderLabels({tr("World"), tr("Size")});
    m_worlds->header()->setStretchLastSection(false);
    m_worlds->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_worlds->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_worlds->hide();
    layout->addWidget(m_worlds);
    layout->addStretch();
    connect(&m_worlds_watcher, &QFutureWatcherBase::finished, this,
            &ShareInstanceDialog::worldsLoaded);
    m_worlds_watcher.setFuture(
        QtConcurrent::run(&loadShareableWorlds, m_instance->worldDir()));

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_share = buttons->button(QDialogButtonBox::Ok);
    m_share->setText(tr("Share"));
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this,
            &ShareInstanceDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(m_name, &QLineEdit::textChanged, this,
            &ShareInstanceDialog::nameChanged);
    nameChanged(m_name->text());

    m_name->setMinimumWidth(360);
    // Some Wayland compositors, like Hyprland, only follow a window that gets
    // smaller if it has a fixed size
    layout->setSizeConstraint(QLayout::SetFixedSize);
}

void ShareInstanceDialog::nameChanged(const QString& name)
{
    m_share->setEnabled(!name.trimmed().isEmpty());
}

void ShareInstanceDialog::worldsLoaded()
{
    const auto worlds = m_worlds_watcher.result();
    for (const auto& world : worlds)
    {
        auto* item = new QTreeWidgetItem(
            m_worlds,
            {world.name(), locale().formattedDataSize(world.bytes())});
        item->setData(0, Qt::UserRole, world.folderName());
        item->setToolTip(0, world.folderName());
        item->setCheckState(0, Qt::Unchecked);
    }
    m_worlds->sortItems(0, Qt::AscendingOrder);
    m_worlds_choice->setItemText(0, worlds.isEmpty()
                                        ? tr("This instance has no worlds")
                                        : tr("Don't share worlds"));
    m_worlds_choice->setEnabled(!worlds.isEmpty());
}

void ShareInstanceDialog::worldsChoiceChanged()
{
    m_worlds->setVisible(m_worlds_choice->currentData().value<WorldsChoice>() ==
                         WorldsChoice::Selected);
}

QStringList ShareInstanceDialog::selectedWorlds() const
{
    const auto choice = m_worlds_choice->currentData().value<WorldsChoice>();
    QStringList selected;
    if (choice == WorldsChoice::None)
    {
        return selected;
    }
    for (int i = 0; i < m_worlds->topLevelItemCount(); i++)
    {
        const auto* item = m_worlds->topLevelItem(i);
        if (choice == WorldsChoice::All || item->checkState(0) == Qt::Checked)
        {
            selected.append(item->data(0, Qt::UserRole).toString());
        }
    }
    return selected;
}

void ShareInstanceDialog::accept()
{
    if (share())
    {
        QDialog::accept();
    }
}

bool ShareInstanceDialog::share()
{
    const auto worlds = selectedWorlds();
    if (!worlds.isEmpty() && m_instance->isRunning())
    {
        QMessageBox::warning(this, tr("Error"),
                             tr("Close the game before sharing worlds. They "
                                "could be damaged if the game saves them at "
                                "the same time."));
        return false;
    }

    auto* shares = APPLICATION->modpackShares();

    const auto name = m_name->text().trimmed();

    auto* profile = m_instance->getPackProfile();
    if (profile->rowCount() == 0)
    {
        // The components are only loaded once something needs them. This also
        // converts the files of old instances.
        profile->reload(Net::Mode::Offline);
    }
    profile->saveNow();

    InstancePackTask::Options options;
    options.instanceRoot = m_instance->instanceRoot();
    options.blockedPaths =
        ModpackExport::defaultBlockedPaths(*m_instance, worlds);
    const auto* icon = APPLICATION->icons()->icon(m_instance->iconKey());
    if (icon && !icon->isBuiltIn())
    {
        options.iconPath = icon->getFilePath();
    }
    options.outputPath = shares->createPackPath(
        FS::removeInvalidFilenameChars(QString(name + u".zip"_s)));
    if (options.outputPath.isEmpty())
    {
        QMessageBox::warning(this, tr("Error"),
                             tr("Can't create a folder for the instance."));
        return false;
    }

    InstancePackTask task(options);
    ProgressDialog progress(this);
    progress.setWindowTitle(tr("Sharing %1").arg(name));
    progress.setSkipButton(true, tr("Abort"));
    if (progress.execWithTask(&task) != QDialog::Accepted)
    {
        shares->discard(options.outputPath);
        if (task.getState() != Task::State::AbortedByUser)
        {
            QMessageBox::warning(this, tr("Error"), task.failReason());
        }
        return false;
    }

    m_share_id = shares->add(options.outputPath, name,
                             m_availability->currentData().toBool());
    if (m_share_id.isEmpty())
    {
        shares->discard(options.outputPath);
        QMessageBox::warning(this, tr("Error"),
                             tr("The shared instance couldn't be saved."));
        return false;
    }

    return true;
}
