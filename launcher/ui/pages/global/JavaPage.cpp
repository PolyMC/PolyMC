// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "JavaPage.h"
#include "JavaCommon.h"
#include "ui_JavaPage.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QSpinBox>
#include <QStyle>
#include <QTabBar>
#include <QHeaderView>

#include <algorithm>
#include <limits>
#include <memory>

#include "ui/dialogs/CustomMessageBox.h"
#include "ui/dialogs/JavaInstallDialog.h"
#include "ui/dialogs/VersionSelectDialog.h"

#include "java/JavaInstall.h"
#include "java/JavaInstallList.h"

#include "DesktopServices.h"
#include "java/JavaUtils.h"
#include "settings/SettingsObject.h"

#include <FileSystem.h>
#include "Application.h"
#include "SystemInformation.h"

using namespace Qt::StringLiterals;

JavaPage::JavaPage(QWidget* parent) : QWidget(parent), ui(new Ui::JavaPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->hide();

    if (auto sysMem = SystemInformation::getSystemMemoryInMiB(); sysMem > 0)
    {
        int maxMem = static_cast<int>(std::min<uint64_t>(
            sysMem, static_cast<uint64_t>(std::numeric_limits<int>::max())));
        ui->minMemSpinBox->setMaximum(maxMem);
        ui->maxMemSpinBox->setMaximum(maxMem);
    }
    ui->lowMemWarnWidget->hide();

    // TODO(crueter): add warning theme icons.
    ui->lowMemWarnIcon->setPixmap(
        style()
            ->standardIcon(QStyle::SP_MessageBoxWarning, nullptr, this)
            .pixmap(24));

    connect(ui->minMemSpinBox, &QSpinBox::editingFinished, this,
            &JavaPage::normalizeMemory);

    connect(ui->maxMemSpinBox, &QSpinBox::valueChanged, this,
            &JavaPage::updateMemoryWarning);

    connect(ui->maxMemSpinBox, &QSpinBox::editingFinished, this,
            &JavaPage::normalizeMemory);

    updateMemoryWarning();

    for (auto provider : JavaRuntime::allProviders())
    {
        ui->javaProviderComboBox->addItem(JavaRuntime::providerName(provider),
                                          JavaRuntime::providerId(provider));
    }
    connect(ui->automaticJavaCheckbox, &QCheckBox::toggled,
            ui->javaProviderComboBox, &QWidget::setEnabled);

    ui->installedJavaTree->header()->setSectionResizeMode(
        0, QHeaderView::ResizeToContents);
    ui->installedJavaTree->header()->setSectionResizeMode(
        1, QHeaderView::ResizeToContents);
    connect(ui->installedJavaTree, &QTreeWidget::currentItemChanged, this,
            &JavaPage::updateJavaButtons);

    loadSettings();
    refreshInstalledJava();
}

JavaPage::~JavaPage()
{
    delete ui;
}

bool JavaPage::apply()
{
    applySettings();
    return true;
}

void JavaPage::applySettings()
{
    auto s = APPLICATION->settings();

    // Memory
    int min = ui->minMemSpinBox->value();
    int max = ui->maxMemSpinBox->value();
    if (min < max)
    {
        s->set(u"MinMemAlloc"_s, min);
        s->set(u"MaxMemAlloc"_s, max);
    }
    else
    {
        s->set(u"MinMemAlloc"_s, max);
        s->set(u"MaxMemAlloc"_s, min);
    }
    s->set(u"PermGen"_s, ui->permGenSpinBox->value());

    // Java Settings
    s->set(u"JavaPath"_s, ui->javaPathTextBox->text());
    s->set(u"JvmArgs"_s, ui->jvmArgsTextBox->toPlainText().replace(u"\n"_s, u" "_s));
    s->set(u"IgnoreJavaCompatibility"_s,
           ui->skipCompatibilityCheckbox->isChecked());
    s->set(u"IgnoreJavaWizard"_s, ui->skipJavaWizardCheckbox->isChecked());
    s->set(u"AutomaticJava"_s, ui->automaticJavaCheckbox->isChecked());
    s->set(u"AutomaticJavaProvider"_s,
           ui->javaProviderComboBox->currentData().toString());
    JavaCommon::checkJVMArgs(s->get(u"JvmArgs"_s).toString(),
                             this->parentWidget());
}
void JavaPage::loadSettings()
{
    auto s = APPLICATION->settings();
    // Memory
    int min = s->get(u"MinMemAlloc"_s).toInt();
    int max = s->get(u"MaxMemAlloc"_s).toInt();
    if (min < max)
    {
        ui->minMemSpinBox->setValue(min);
        ui->maxMemSpinBox->setValue(max);
    }
    else
    {
        ui->minMemSpinBox->setValue(max);
        ui->maxMemSpinBox->setValue(min);
    }
    ui->permGenSpinBox->setValue(s->get(u"PermGen"_s).toInt());

    // Java Settings
    ui->javaPathTextBox->setText(s->get(u"JavaPath"_s).toString());
    ui->jvmArgsTextBox->setPlainText(s->get(u"JvmArgs"_s).toString());
    ui->skipCompatibilityCheckbox->setChecked(
        s->get(u"IgnoreJavaCompatibility"_s).toBool());
    ui->skipJavaWizardCheckbox->setChecked(s->get(u"IgnoreJavaWizard"_s).toBool());

    ui->automaticJavaCheckbox->setChecked(s->get(u"AutomaticJava"_s).toBool());
    ui->javaProviderComboBox->setEnabled(
        ui->automaticJavaCheckbox->isChecked());
    int providerIndex = ui->javaProviderComboBox->findData(
        s->get(u"AutomaticJavaProvider"_s).toString());
    ui->javaProviderComboBox->setCurrentIndex(providerIndex >= 0 ? providerIndex
                                                                 : 0);
}

void JavaPage::refreshInstalledJava()
{
    m_installedJava = JavaRuntime::installedRuntimes();
    ui->installedJavaTree->clear();
    for (auto& runtime : m_installedJava)
    {
        auto item = new QTreeWidgetItem(ui->installedJavaTree);
        item->setText(0, runtime.displayName());
        item->setText(1, QString::number(runtime.major));
        item->setText(2, runtime.javaPath);
        item->setToolTip(2, runtime.javaPath);
    }
    updateJavaButtons();
}

std::optional<JavaRuntime::InstalledRuntime> JavaPage::selectedRuntime() const
{
    auto item = ui->installedJavaTree->currentItem();
    if (!item)
    {
        return std::nullopt;
    }
    int index = ui->installedJavaTree->indexOfTopLevelItem(item);
    if (index < 0 || index >= m_installedJava.size())
    {
        return std::nullopt;
    }
    return m_installedJava[index];
}

void JavaPage::updateJavaButtons()
{
    bool selected = selectedRuntime().has_value();
    ui->removeJavaBtn->setEnabled(selected);
    ui->useJavaBtn->setEnabled(selected);
}

void JavaPage::on_installJavaBtn_clicked()
{
    JavaInstallDialog::pickAndInstall(this);
    refreshInstalledJava();
}

void JavaPage::on_removeJavaBtn_clicked()
{
    auto runtime = selectedRuntime();
    if (!runtime)
    {
        return;
    }

    auto answer = CustomMessageBox::selectable(
                      this, tr("Remove Java"),
                      tr("Remove %1?\nThis deletes %2")
                          .arg(runtime->displayName(), runtime->directory),
                      QMessageBox::Question, QMessageBox::Yes | QMessageBox::No,
                      QMessageBox::No)
                      ->exec();
    if (answer != QMessageBox::Yes)
    {
        return;
    }

    if (!JavaRuntime::removeRuntime(*runtime))
    {
        CustomMessageBox::selectable(
            this, tr("Remove Java"),
            tr("Could not delete %1. Is it still in use?")
                .arg(runtime->directory),
            QMessageBox::Warning)
            ->exec();
    }
    else if (ui->javaPathTextBox->text() == runtime->javaPath)
    {
        ui->javaPathTextBox->clear();
    }
    refreshInstalledJava();
}

void JavaPage::on_useJavaBtn_clicked()
{
    if (auto runtime = selectedRuntime())
    {
        ui->javaPathTextBox->setText(runtime->javaPath);
    }
}

void JavaPage::on_openJavaFolderBtn_clicked()
{
    DesktopServices::openPath(JavaRuntime::runtimesRoot(), true);
}

void JavaPage::updateMemoryWarning()
{
    int maxMem = ui->maxMemSpinBox->value();

    if (maxMem < 1024)
    {
        ui->lowMemWarnLabel->setText(
            tr("Allocating less than 1024 MiB may cause performance issues on "
               "newer versions! Use with caution."));
        ui->lowMemWarnWidget->show();
    }
    else
    {
        ui->lowMemWarnWidget->hide();
    }
}

void JavaPage::normalizeMemory()
{
    int minMem = ui->minMemSpinBox->value();
    int maxMem = ui->maxMemSpinBox->value();

    if (minMem > maxMem)
    {
        ui->maxMemSpinBox->setValue(minMem);
    }
}

void JavaPage::on_javaDetectBtn_clicked()
{
    if (JavaUtils::getJavaCheckPath().isEmpty())
    {
        JavaCommon::javaCheckNotFound(this);
        return;
    }

    JavaInstallPtr java;

    VersionSelectDialog vselect(APPLICATION->javalist(),
                                tr("Select a Java version"), this, true);
    vselect.setResizeOn(2);
    vselect.exec();

    if (vselect.result() == QDialog::Accepted && vselect.selectedVersion())
    {
        java =
            std::dynamic_pointer_cast<JavaInstall>(vselect.selectedVersion());
        ui->javaPathTextBox->setText(java->path);
    }
}

void JavaPage::on_javaBrowseBtn_clicked()
{
    QString raw_path =
        QFileDialog::getOpenFileName(this, tr("Find Java executable"));

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (raw_path.isEmpty())
    {
        return;
    }

    QString cooked_path = FS::normalizePath(raw_path);
    QFileInfo javaInfo(cooked_path);
    ;
    if (!javaInfo.exists() || !javaInfo.isExecutable())
    {
        return;
    }
    ui->javaPathTextBox->setText(cooked_path);
}

void JavaPage::on_javaTestBtn_clicked()
{
    if (checker)
    {
        return;
    }
    checker.reset(new JavaCommon::TestCheck(
        this, ui->javaPathTextBox->text(),
        ui->jvmArgsTextBox->toPlainText().replace(u"\n"_s, u" "_s),
        ui->minMemSpinBox->value(), ui->maxMemSpinBox->value(),
        ui->permGenSpinBox->value()));
    connect(checker.get(), &JavaCommon::TestCheck::finished, this,
            &JavaPage::checkerFinished);
    checker->run();
}

void JavaPage::checkerFinished()
{
    checker.reset();
}

void JavaPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_JavaPage.cpp"
