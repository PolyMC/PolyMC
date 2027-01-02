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

#include "LogPage.h"
#include "ui_LogPage.h"

#include <QApplication>
#include <QDateTime>
#include <QFont>
#include <QIdentityProxyModel>
#include <QKeySequence>
#include <QLineEdit>
#include <QModelIndex>
#include <QPointer>
#include <QShortcut>
#include <QString>
#include <QTabBar>
#include <QVariant>

#include <memory>

#include "Application.h"
#include "MessageLevel.h"
#include "settings/SettingsObject.h"

#include "ui/GuiUtil.h"
#include "ui/ColorCache.h"

#include <BuildConfig.h>

using namespace Qt::StringLiterals;

QIcon LogPage::icon() const
{
    return APPLICATION->getThemedIcon(u"log"_s);
}

namespace
{
QShortcut* newShortcut(QWidget* parent, QKeySequence::StandardKey key)
{
    return new QShortcut(QKeySequence(key), parent);
}
}  // namespace

class LogFormatProxyModel : public QIdentityProxyModel
{
public:
    LogFormatProxyModel(QObject* parent = nullptr) : QIdentityProxyModel(parent)
    {
    }
    QVariant data(const QModelIndex& index, int role) const override
    {
        switch (role)
        {
            case Qt::FontRole:
                return m_font;
            case Qt::ForegroundRole:
            {
                const auto level = static_cast<MessageLevel::Enum>(
                    QIdentityProxyModel::data(index, LogModel::LevelRole)
                        .toInt());
                return m_colors->getFront(level);
            }
            case Qt::BackgroundRole:
            {
                const auto level = static_cast<MessageLevel::Enum>(
                    QIdentityProxyModel::data(index, LogModel::LevelRole)
                        .toInt());
                return m_colors->getBack(level);
            }
            default:
                return QIdentityProxyModel::data(index, role);
        }
    }

    void setFont(const QFont& font)
    {
        m_font = font;
    }

    void setColors(LogColorCache* colors)
    {
        m_colors.reset(colors);
    }

private:
    QFont m_font;
    std::unique_ptr<LogColorCache> m_colors;
};

LogPage::LogPage(InstancePtr instance, QWidget* parent)
    : QWidget(parent), ui(std::make_unique<Ui::LogPage>()), m_instance(instance)
{
    ui->setupUi(this);
    connect(ui->btnPaste, &QAbstractButton::clicked, this,
            &LogPage::onBtnPasteClicked);
    connect(ui->btnCopy, &QAbstractButton::clicked, this,
            &LogPage::onBtnCopyClicked);
    connect(ui->btnClear, &QAbstractButton::clicked, this,
            &LogPage::onBtnClearClicked);
    connect(ui->btnBottom, &QAbstractButton::clicked, this,
            &LogPage::onBtnBottomClicked);
    connect(ui->trackLogCheckbox, &QAbstractButton::clicked, this,
            &LogPage::onTrackLogClicked);
    connect(ui->wrapCheckbox, &QAbstractButton::clicked, this,
            &LogPage::onWrapClicked);
    connect(ui->findButton, &QAbstractButton::clicked, this,
            &LogPage::onFindClicked);
    ui->tabWidget->tabBar()->hide();

    m_proxy = new LogFormatProxyModel(this);
    // set up text colors in the log proxy and adapt them to the current theme
    // foreground and background
    {
        const auto original_foreground =
            ui->text->palette().color(ui->text->foregroundRole());
        const auto original_background =
            ui->text->palette().color(ui->text->backgroundRole());
        m_proxy->setColors(
            new LogColorCache(original_foreground, original_background));
    }

    // set up fonts in the log proxy
    m_proxy->setFont(GuiUtil::consoleFont());

    ui->text->setModel(m_proxy);

    // set up instance and launch process recognition
    {
        if (auto* launch_task = m_instance->getLaunchTask())
        {
            setInstanceLaunchTaskChanged(launch_task, true);
        }
        connect(m_instance.get(), &MinecraftInstance::launchTaskChanged, this,
                &LogPage::onInstanceLaunchTaskChanged);
    }

    connect(newShortcut(this, QKeySequence::FindNext), &QShortcut::activated,
            this, &LogPage::findNextActivated);
    connect(newShortcut(this, QKeySequence::FindPrevious),
            &QShortcut::activated, this, &LogPage::findPreviousActivated);

    connect(ui->searchBar, &QLineEdit::returnPressed, this,
            &LogPage::onFindClicked);
}

LogPage::~LogPage() = default;

void LogPage::focusSearch()
{
    findActivated();
}

void LogPage::modelStateToUI()
{
    if (m_model->wrapLines())
    {
        ui->text->setWordWrap(true);
        ui->wrapCheckbox->setCheckState(Qt::Checked);
    }
    else
    {
        ui->text->setWordWrap(false);
        ui->wrapCheckbox->setCheckState(Qt::Unchecked);
    }
    if (m_model->suspended())
    {
        ui->trackLogCheckbox->setCheckState(Qt::Unchecked);
    }
    else
    {
        ui->trackLogCheckbox->setCheckState(Qt::Checked);
    }
}

void LogPage::UIToModelState()
{
    if (!m_model)
    {
        return;
    }
    m_model->setLineWrap(ui->wrapCheckbox->checkState() == Qt::Checked);
    m_model->suspend(ui->trackLogCheckbox->checkState() != Qt::Checked);
}

void LogPage::setInstanceLaunchTaskChanged(LaunchTask* process, bool initial)
{
    m_process = process;
    if (m_process)
    {
        m_model = process->getLogModel();
        m_proxy->setSourceModel(m_model);
        if (initial)
        {
            modelStateToUI();
        }
        else
        {
            UIToModelState();
        }
    }
    else
    {
        m_proxy->setSourceModel(nullptr);
        m_model = nullptr;
    }
}

void LogPage::onInstanceLaunchTaskChanged(LaunchTask* process)
{
    setInstanceLaunchTaskChanged(process, false);
}

bool LogPage::apply()
{
    return true;
}

bool LogPage::shouldDisplay() const
{
    return m_instance->isRunning() || m_proxy->rowCount() > 0;
}

void LogPage::onBtnPasteClicked()
{
    if (!m_model)
    {
        return;
    }

    // FIXME: turn this into a proper task and move the upload logic out of
    // GuiUtil!
    m_model->append(
        MessageLevel::Launcher,
        u"%2: Log upload triggered at: %1"_s
            .arg(QDateTime::currentDateTime().toString(Qt::RFC2822Date),
                 QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
    QPointer<LogPage> self(this);
    QPointer<LogModel> model = m_model;
    const auto url = GuiUtil::uploadPaste(model->toPlainText(), this);
    if (!self || !model || m_model != model)
    {
        return;
    }
    if (!url.isEmpty())
    {
        m_model->append(MessageLevel::Launcher,
                        u"%2: Log uploaded to: %1"_s
                            .arg(url, QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
    }
    else
    {
        m_model->append(
            MessageLevel::Error,
            u"%1: Log upload failed!"_s.arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME)));
    }
}

void LogPage::onBtnCopyClicked()
{
    if (!m_model)
    {
        return;
    }
    m_model->append(
        MessageLevel::Launcher,
        u"Clipboard copy at: %1"_s
            .arg(QDateTime::currentDateTime().toString(Qt::RFC2822Date)));
    GuiUtil::setClipboardText(m_model->toPlainText());
}

void LogPage::onBtnClearClicked()
{
    if (!m_model)
    {
        return;
    }
    m_model->clear();
    m_container->refreshContainer();
}

void LogPage::onBtnBottomClicked()
{
    ui->text->scrollToBottom();
}

void LogPage::onTrackLogClicked(bool checked)
{
    if (!m_model)
    {
        return;
    }
    m_model->suspend(!checked);
}

void LogPage::onWrapClicked(bool checked)
{
    ui->text->setWordWrap(checked);
    if (!m_model)
    {
        return;
    }
    m_model->setLineWrap(checked);
}

void LogPage::onFindClicked()
{
    const auto modifiers = QApplication::keyboardModifiers();
    const bool reverse = modifiers & Qt::ShiftModifier;
    ui->text->findNext(ui->searchBar->text(), reverse);
}

void LogPage::findNextActivated()
{
    ui->text->findNext(ui->searchBar->text(), false);
}

void LogPage::findPreviousActivated()
{
    ui->text->findNext(ui->searchBar->text(), true);
}

void LogPage::findActivated()
{
    // focus the search bar if it doesn't have focus
    if (!ui->searchBar->hasFocus())
    {
        ui->searchBar->setFocus();
        ui->searchBar->selectAll();
    }
}

void LogPage::retranslate()
{
    ui->retranslateUi(this);
}

#include "moc_LogPage.cpp"
