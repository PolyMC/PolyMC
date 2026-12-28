// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2026 crueter <crueter@crueter.xyz>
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
 */

#include "WorldDataPacksDialog.h"
#include "ui/pages/instance/ExternalResourcesPage.h"

#include <QKeySequence>
#include <QShortcut>

#include <algorithm>

using namespace Qt::StringLiterals;

WorldDataPacksDialog::WorldDataPacksDialog(MinecraftInstance* instance,
                                           const QString& world,
                                           const QString& directory,
                                           QWidget* parent)
    : QDialog(parent),
      m_model(std::make_unique<ResourceFolderModel>(
          directory, ResourceFolderModel::Kind::DataPack, true)),
      m_verticalLayout(new QVBoxLayout(this)),
      m_page(new ExternalResourcesPage(instance, m_model.get(),
                                       ResourcePageSpec::dataPacks(), this))
{
    setObjectName(QStringLiteral("WorldDataPacksDialog"));
    m_verticalLayout->setObjectName(QStringLiteral("verticalLayout"));

    m_model->enableAdding(true);
    if (instance)
    {
        m_model->disableInteraction(instance->isRunning());
        connect(instance, &MinecraftInstance::runningStatusChanged,
                m_model.get(), &ResourceFolderModel::disableInteraction);
    }

    m_page->setWindowFlag(Qt::Window, false);
    m_verticalLayout->addWidget(m_page);
    m_page->show();

    if (parent)
    {
        resize(std::max(0.75 * parent->width(), 400.0),
               std::max(0.75 * parent->height(), 400.0));
    }
    else
    {
        resize(800, 600);
    }

    setWindowTitle(tr("Datapacks - %1").arg(world));
    setWindowModality(Qt::WindowModal);

    m_page->openedImpl();

    auto* find_shortcut = new QShortcut(QKeySequence::Find, this);
    connect(find_shortcut, &QShortcut::activated, this,
            &WorldDataPacksDialog::focusSearch);
}

WorldDataPacksDialog::~WorldDataPacksDialog()
{
    m_page->closedImpl();
}

void WorldDataPacksDialog::focusSearch()
{
    m_page->focusSearch();
}

#include "moc_WorldDataPacksDialog.cpp"
