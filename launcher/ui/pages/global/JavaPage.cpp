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

QIcon JavaPage::icon() const
{
    return APPLICATION->getThemedIcon(u"java"_s);
}

JavaPage::JavaPage(QWidget* parent) : QWidget(parent), ui(new Ui::JavaPage)
{
    ui->setupUi(this);
    ui->tabWidget->tabBar()->hide();

    if (const auto system_memory = SystemInformation::getSystemMemoryInMiB();
        system_memory > 0)
    {
        const int max_memory = static_cast<int>(std::min<uint64_t>(
            system_memory,
            static_cast<uint64_t>(std::numeric_limits<int>::max())));
        ui->minMemSpinBox->setMaximum(max_memory);
        ui->maxMemSpinBox->setMaximum(max_memory);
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

    for (const auto provider : JavaRuntime::allProviders())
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
    const auto settings = APPLICATION->settings();

    // Memory
    const int min_memory = ui->minMemSpinBox->value();
    const int max_memory = ui->maxMemSpinBox->value();
    if (min_memory < max_memory)
    {
        settings->set(u"MinMemAlloc"_s, min_memory);
        settings->set(u"MaxMemAlloc"_s, max_memory);
    }
    else
    {
        settings->set(u"MinMemAlloc"_s, max_memory);
        settings->set(u"MaxMemAlloc"_s, min_memory);
    }
    settings->set(u"PermGen"_s, ui->permGenSpinBox->value());

    // Java Settings
    settings->set(u"JavaPath"_s, ui->javaPathTextBox->text());
    settings->set(u"JvmArgs"_s,
                  ui->jvmArgsTextBox->toPlainText().replace(u"\n"_s, u" "_s));
    settings->set(u"IgnoreJavaCompatibility"_s,
                  ui->skipCompatibilityCheckbox->isChecked());
    settings->set(u"IgnoreJavaWizard"_s,
                  ui->skipJavaWizardCheckbox->isChecked());
    settings->set(u"AutomaticJava"_s, ui->automaticJavaCheckbox->isChecked());
    settings->set(u"AutomaticJavaProvider"_s,
                  ui->javaProviderComboBox->currentData().toString());
    JavaCommon::checkJVMArgs(settings->get(u"JvmArgs"_s).toString(),
                             this->parentWidget());
}
void JavaPage::loadSettings()
{
    const auto settings = APPLICATION->settings();
    // Memory
    const int min_memory = settings->get(u"MinMemAlloc"_s).toInt();
    const int max_memory = settings->get(u"MaxMemAlloc"_s).toInt();
    if (min_memory < max_memory)
    {
        ui->minMemSpinBox->setValue(min_memory);
        ui->maxMemSpinBox->setValue(max_memory);
    }
    else
    {
        ui->minMemSpinBox->setValue(max_memory);
        ui->maxMemSpinBox->setValue(min_memory);
    }
    ui->permGenSpinBox->setValue(settings->get(u"PermGen"_s).toInt());

    // Java Settings
    ui->javaPathTextBox->setText(settings->get(u"JavaPath"_s).toString());
    ui->jvmArgsTextBox->setPlainText(settings->get(u"JvmArgs"_s).toString());
    ui->skipCompatibilityCheckbox->setChecked(
        settings->get(u"IgnoreJavaCompatibility"_s).toBool());
    ui->skipJavaWizardCheckbox->setChecked(
        settings->get(u"IgnoreJavaWizard"_s).toBool());

    ui->automaticJavaCheckbox->setChecked(
        settings->get(u"AutomaticJava"_s).toBool());
    ui->javaProviderComboBox->setEnabled(
        ui->automaticJavaCheckbox->isChecked());
    const int provider_index = ui->javaProviderComboBox->findData(
        settings->get(u"AutomaticJavaProvider"_s).toString());
    ui->javaProviderComboBox->setCurrentIndex(
        provider_index >= 0 ? provider_index : 0);
}

void JavaPage::refreshInstalledJava()
{
    m_installedJava = JavaRuntime::installedRuntimes();
    ui->installedJavaTree->clear();
    for (const auto& runtime : m_installedJava)
    {
        auto* item = new QTreeWidgetItem(ui->installedJavaTree);
        item->setText(0, runtime.displayName());
        item->setText(1, QString::number(runtime.major));
        item->setText(2, runtime.javaPath);
        item->setToolTip(2, runtime.javaPath);
    }
    updateJavaButtons();
}

std::optional<JavaRuntime::InstalledRuntime> JavaPage::selectedRuntime() const
{
    auto* item = ui->installedJavaTree->currentItem();
    if (!item)
    {
        return std::nullopt;
    }
    const int index = ui->installedJavaTree->indexOfTopLevelItem(item);
    if (index < 0 || index >= m_installedJava.size())
    {
        return std::nullopt;
    }
    return m_installedJava[index];
}

void JavaPage::updateJavaButtons()
{
    const bool selected = selectedRuntime().has_value();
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
    const auto runtime = selectedRuntime();
    if (!runtime)
    {
        return;
    }

    const auto answer =
        CustomMessageBox::selectable(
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
    if (const auto runtime = selectedRuntime())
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
    const int max_memory = ui->maxMemSpinBox->value();

    if (max_memory < 1024)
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
    const int min_memory = ui->minMemSpinBox->value();
    const int max_memory = ui->maxMemSpinBox->value();

    if (min_memory > max_memory)
    {
        ui->maxMemSpinBox->setValue(min_memory);
    }
}

void JavaPage::on_javaDetectBtn_clicked()
{
    if (JavaUtils::getJavaCheckPath().isEmpty())
    {
        JavaCommon::javaCheckNotFound(this);
        return;
    }

    VersionSelectDialog version_select(APPLICATION->javalist(),
                                       tr("Select a Java version"), this, true);
    version_select.setResizeOn(2);
    version_select.exec();

    if (version_select.result() == QDialog::Accepted &&
        version_select.selectedVersion())
    {
        const auto java = std::dynamic_pointer_cast<JavaInstall>(
            version_select.selectedVersion());
        ui->javaPathTextBox->setText(java->path);
    }
}

void JavaPage::on_javaBrowseBtn_clicked()
{
    const QString raw_path =
        QFileDialog::getOpenFileName(this, tr("Find Java executable"));

    // do not allow current dir - it's dirty. Do not allow dirs that don't exist
    if (raw_path.isEmpty())
    {
        return;
    }

    const QString cooked_path = FS::normalizePath(raw_path);
    const QFileInfo java_info(cooked_path);
    if (!java_info.exists() || !java_info.isExecutable())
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
