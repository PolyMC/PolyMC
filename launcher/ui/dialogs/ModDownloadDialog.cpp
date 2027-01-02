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

#include "ModDownloadDialog.h"
#include "Logging.h"

#include "Application.h"
#include "ReviewMessageBox.h"

#include <QByteArray>
#include <QDebug>
#include <QDialogButtonBox>
#include <QLayout>
#include <QPushButton>
#include <QSizePolicy>
#include <utility>

#include "ModDownloadTask.h"
#include "ProgressDialog.h"
#include "ScrollMessageBox.h"
#include "minecraft/mod/ResourceFolderModel.h"
#include "modplatform/ResolveDependenciesTask.h"
#include "modplatform/modrinth/ModrinthSource.h"
#include "ui/pages/modplatform/modrinth/ModrinthSourceIcons.h"
#include "ui/pages/modplatform/ModPage.h"
#include "ui/pages/modplatform/flame/FlameModPage.h"
#include "ui/pages/modplatform/modrinth/ModrinthModPage.h"
#include "ui/widgets/PageContainer.h"

using namespace Qt::StringLiterals;

ModDownloadDialog::ModDownloadDialog(ResourceFolderModel* mods,
                                     QWidget* parent,
    ModAPI::ResourceType type, MinecraftInstance* instance)
    : QDialog(parent),
      mods(mods),
      m_verticalLayout(new QVBoxLayout(this)),
      m_type(type),
      m_typeString(m_type == ModAPI::Mod ? tr("mods") : tr("packs")),
      m_instance(instance)
{
    setObjectName(QStringLiteral("ModDownloadDialog"));
    m_verticalLayout->setObjectName(QStringLiteral("verticalLayout"));

    if (parent)
    {
        const double target_w = 0.5 * parent->width();
        const double target_h = 0.75 * parent->height();
        resize(static_cast<int>(qMax(target_w, 400.0)),
               static_cast<int>(qMax(target_h, 400.0)));
    }
    else
    {
        resize(800, 600);
    }

    setWindowIcon(APPLICATION->getThemedIcon(u"new"_s));
    // NOTE: m_buttons must be initialized before PageContainer, because it
    // indirectly accesses m_buttons through setSuggestedPack! Do not move this
    // below.
    m_buttons =
        new QDialogButtonBox(QDialogButtonBox::Help | QDialogButtonBox::Ok |
                             QDialogButtonBox::Cancel);
    m_buttons->setObjectName(QStringLiteral("buttonBox"));

    m_container = new PageContainer(this);
    m_container->setSizePolicy(QSizePolicy::Policy::Preferred,
                               QSizePolicy::Policy::Expanding);
    m_container->layout()->setContentsMargins(0, 0, 0, 0);
    m_verticalLayout->addWidget(m_container);

    m_container->addButtons(m_buttons);

    connect(m_container, &PageContainer::selectedPageChanged, this,
            &ModDownloadDialog::selectedPageChanged);

    // Bonk Qt over its stupid head and make sure it understands which button is
    // the default one... See:
    // https://stackoverflow.com/questions/24556831/qbuttonbox-set-default-button
    auto* ok_button = m_buttons->button(QDialogButtonBox::Ok);
    ok_button->setObjectName(QStringLiteral("okButton"));
    ok_button->setEnabled(false);
    ok_button->setDefault(true);
    ok_button->setAutoDefault(true);
    ok_button->setText(tr("Review and confirm"));
    ok_button->setShortcut(QKeySequence(u"Ctrl+Return"_s));
    ok_button->setToolTip(
        tr("Opens a new popup to review your selected %1 and confirm your "
           "selection. Shortcut: Ctrl+Return")
            .arg(m_typeString));
    connect(ok_button, &QPushButton::clicked, this,
            &ModDownloadDialog::confirm);

    auto* cancel_button = m_buttons->button(QDialogButtonBox::Cancel);
    cancel_button->setObjectName(QStringLiteral("cancelButton"));
    cancel_button->setDefault(false);
    cancel_button->setAutoDefault(false);
    connect(cancel_button, &QPushButton::clicked, this,
            &ModDownloadDialog::reject);

    auto* help_button = m_buttons->button(QDialogButtonBox::Help);
    help_button->setObjectName(QStringLiteral("helpButton"));
    help_button->setDefault(false);
    help_button->setAutoDefault(false);
    connect(help_button, &QPushButton::clicked, m_container,
            &PageContainer::help);

    setWindowModality(Qt::WindowModal);
    setWindowTitle(dialogTitle());

    restoreGeometry(QByteArray::fromBase64(
        APPLICATION->settings()->get(u"ModDownloadGeometry"_s).toByteArray()));

    m_container->selectPage(APPLICATION->settings()
                                ->get(u"DefaultModPlatform"_s)
                                .toString()
                                .toLower());
}

QString ModDownloadDialog::dialogTitle()
{
    return tr("Download %1").arg(m_typeString);
}

void ModDownloadDialog::reject()
{
    APPLICATION->settings()->set(u"ModDownloadGeometry"_s,
                                 saveGeometry().toBase64());
    QDialog::reject();
}

void ModDownloadDialog::confirm()
{
    if (!resolveDependencies())
    {
        return;
    }

    QStringList keys;
    keys.reserve(static_cast<qsizetype>(modTask.size()));
    for (const auto& [name, task] : modTask)
    {
        keys.append(name);
    }
    keys.sort(Qt::CaseInsensitive);

    std::unique_ptr<ReviewMessageBox> confirm_dialog(ReviewMessageBox::create(
        this, tr("Confirm %1 to download").arg(m_typeString)));
    confirm_dialog->setDescription(
        tr("You're about to download the following %1:").arg(m_typeString));
    confirm_dialog->setCheckLabel(
        tr("Only %1 with a check will be downloaded!").arg(m_typeString));

    for (const auto& name : std::as_const(keys))
    {
        confirm_dialog->appendMod({name,
                                   modTask.find(name)->second->getFilename(),
                                   m_required_by.value(name)});
    }

    if (confirm_dialog->exec())
    {
        const auto deselected = confirm_dialog->deselectedMods();
        for (const auto& name : deselected)
        {
            modTask.erase(name);
        }

        this->accept();
    }
}

bool ModDownloadDialog::resolveDependencies()
{
    if (m_type != ModAPI::Mod)
    {
        return true;
    }

    // Look again every time, the picked mods may have changed since, and
    // dependencies of mods that aren't picked anymore shouldn't stay
    const auto previous = m_required_by.keys();
    for (const auto& name : previous)
    {
        removeSelectedMod(name);
    }
    m_required_by.clear();

    QList<ResolveDependenciesTask::Selected> selected;
    for (const auto& [name, task] : modTask)
    {
        selected.append({task->getPack(), task->getVersion()});
    }

    QList<Mod*> installed;
    if (mods && mods->kind() == ResourceFolderModel::Kind::Mod)
    {
        installed = mods->allMods();
    }

    ResolveDependenciesTask task(selected, m_instance, installed);
    ProgressDialog progress_dialog(this);
    progress_dialog.setSkipButton(true, tr("Skip"));
    progress_dialog.execWithTask(&task);

    const bool is_indexed =
        !APPLICATION->settings()->get(u"ModMetadataDisabled"_s).toBool();
    for (const auto& dependency : task.resolved())
    {
        if (modTask.find(dependency.pack.name) != modTask.end())
        {
            continue;
        }
        addSelectedMod(dependency.pack.name,
                       makeUniqueQObjectPtr<ModDownloadTask>(
                           dependency.pack, dependency.version, mods,
                           is_indexed));
        m_required_by.insert(dependency.pack.name, dependency.required_by);
    }

    if (task.unresolved().isEmpty())
    {
        return true;
    }

    ScrollMessageBox message_dialog(
        this, tr("Missing dependencies"),
        tr("The following dependencies could not be downloaded "
           "automatically and may need to be installed manually.<br>"
           "Do you want to continue?"),
        task.unresolvedText());
    message_dialog.setModal(true);
    return message_dialog.exec() != QDialog::Rejected;
}

void ModDownloadDialog::accept()
{
    APPLICATION->settings()->set(u"ModDownloadGeometry"_s,
                                 saveGeometry().toBase64());
    QDialog::accept();
}

QList<BasePage*> ModDownloadDialog::getPages()
{
    QList<BasePage*> pages;

    pages.append(ModrinthModPage::create(this, m_type, m_instance));
    if (APPLICATION->capabilities() & Application::SupportsFlame)
    {
        pages.append(FlameModPage::create(this, m_type, m_instance));
    }
    for (const auto& source : Modrinth::customSources())
    {
        Modrinth::fetchSourceIcon(source);
        pages.append(ModrinthModPage::create(this, m_type, m_instance, source));
    }

    return pages;
}

void ModDownloadDialog::addSelectedMod(const QString& name,
                                       unique_qobject_ptr<ModDownloadTask> task)
{
    Q_ASSERT(task != nullptr);
    removeSelectedMod(name);
    modTask.emplace(name, std::move(task));
    // Picked by hand, it stays picked
    m_required_by.remove(name);

    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(!modTask.empty());
}

void ModDownloadDialog::removeSelectedMod(const QString& name)
{
    modTask.erase(name);
    m_required_by.remove(name);

    m_buttons->button(QDialogButtonBox::Ok)->setEnabled(!modTask.empty());
}

bool ModDownloadDialog::isModSelected(const QString& name,
                                      const QString& filename) const
{
    // FIXME: Is there a way to check for versions without checking the filename
    //        as a heuristic, other than adding such info to ModDownloadTask
    //        itself?
    const auto iter = modTask.find(name);
    return iter != modTask.end() && (iter->second->getFilename() == filename);
}

bool ModDownloadDialog::isModSelected(const QString& name) const
{
    const auto iter = modTask.find(name);
    return iter != modTask.end();
}

std::vector<unique_qobject_ptr<ModDownloadTask>> ModDownloadDialog::getTasks()
{
    std::vector<unique_qobject_ptr<ModDownloadTask>> tasks;
    tasks.reserve(modTask.size());
    for (auto& [name, task] : modTask)
    {
        tasks.push_back(std::move(task));
    }
    modTask.clear();
    return tasks;
}

void ModDownloadDialog::selectedPageChanged(BasePage* previous,
                                            BasePage* selected)
{
    // There is no previous page when the first page gets selected
    if (!previous)
    {
        return;
    }

    auto* previous_page = qobject_cast<ModPage*>(previous->asWidget());
    if (!previous_page)
    {
        qCCritical(lcLauncher) << "Page '" << previous->displayName()
                    << "' in ModDownloadDialog is not a ModPage!";
        return;
    }

    auto* selected_page =
        selected ? qobject_cast<ModPage*>(selected->asWidget()) : nullptr;
    if (!selected_page)
    {
        qCCritical(lcLauncher) << "Page '"
                    << (selected ? selected->displayName() : QString())
                    << "' in ModDownloadDialog is not a ModPage!";
        return;
    }

    // Same effect as having a global search bar
    selected_page->setSearchTerm(previous_page->getSearchTerm());
}

#include "moc_ModDownloadDialog.cpp"
