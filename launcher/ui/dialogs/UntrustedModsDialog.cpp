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

#include "UntrustedModsDialog.h"
#include "ui_UntrustedModsDialog.h"

#include <QAbstractButton>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QPushButton>
#include <QTimer>

#include "FileSystem.h"

using namespace Qt::StringLiterals;

UntrustedModsDialog::UntrustedModsDialog(const QStringList& paths,
                                         QWidget* parent)
    : QDialog(parent), m_ui(new Ui::UntrustedModsDialog)
{
    m_ui->setupUi(this);
    m_ui->modList->addItems(paths);

    auto* ok_button = m_ui->buttonBox->button(QDialogButtonBox::Ok);
    ok_button->setEnabled(false);

    connect(m_ui->confirmCheckbox, &QAbstractButton::toggled, ok_button,
            &QWidget::setEnabled);

    m_ui->confirmCheckbox->setEnabled(false);
    QTimer::singleShot(3000, this, &UntrustedModsDialog::enableConfirmation);
}

UntrustedModsDialog::~UntrustedModsDialog()
{
    delete m_ui;
}

void UntrustedModsDialog::enableConfirmation()
{
    m_ui->confirmCheckbox->setEnabled(true);
}

QStringList UntrustedModsDialog::collectBundledMods(const QString& gameroot)
{
    QStringList untrusted;
    const QDir mc_dir(gameroot);
    const QString mods_path = FS::pathCombine(gameroot, u"mods"_s);
    if (!QDir(mods_path).exists())
    {
        return untrusted;
    }

    QDirIterator it(mods_path, QDir::Files | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories |
                        QDirIterator::FollowSymlinks);
    while (it.hasNext())
    {
        const QString file_path = it.next();
        untrusted.append(mc_dir.relativeFilePath(file_path));
    }
    untrusted.sort();
    return untrusted;
}

#include "moc_UntrustedModsDialog.cpp"
