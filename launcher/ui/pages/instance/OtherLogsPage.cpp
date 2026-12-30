// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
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

#include "OtherLogsPage.h"
#include "ui_OtherLogsPage.h"

#include <QApplication>
#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QKeySequence>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QShortcut>
#include <QSignalBlocker>
#include <QString>
#include <QStringList>
#include <QTabBar>
#include <QTextDocument>

#include <utility>

#include "Application.h"
#include "FileSystem.h"
#include "GZip.h"
#include "RecursiveFileSystemWatcher.h"
#include "ui/GuiUtil.h"

using namespace Qt::StringLiterals;

namespace
{
int showFileListMessageBox(QWidget* parent, QMessageBox::Icon icon,
                           const QString& title, const QString& shortmsg,
                           const QString& longmsg, const QStringList& files,
                           QMessageBox::StandardButtons buttons)
{
    QPointer<QMessageBox> box = new QMessageBox(parent);
    box->setWindowTitle(title);
    if (files.size() > 5)
    {
        box->setText(longmsg);
        box->setDetailedText(files.join(u'\n'));
    }
    else
    {
        box->setText(shortmsg.arg(files.join(u'\n')));
    }
    box->setStandardButtons(buttons);
    box->setDefaultButton(QMessageBox::Ok);
    box->setIcon(icon);
    box->setTextInteractionFlags(Qt::TextBrowserInteraction);
    const int answer = box->exec();
    delete box.data();
    return answer;
}
}  // namespace

OtherLogsPage::OtherLogsPage(const QString& path, PathMatcher filter,
                             QWidget* parent)
    : QWidget(parent),
      ui(std::make_unique<Ui::OtherLogsPage>()),
      m_path(path),
      m_watcher(new RecursiveFileSystemWatcher(this))
{
    ui->setupUi(this);
    connect(ui->selectLogBox, &QComboBox::currentIndexChanged, this,
            &OtherLogsPage::onSelectLogChanged);
    connect(ui->btnReload, &QAbstractButton::clicked, this,
            &OtherLogsPage::onBtnReloadClicked);
    connect(ui->btnPaste, &QAbstractButton::clicked, this,
            &OtherLogsPage::onBtnPasteClicked);
    connect(ui->btnCopy, &QAbstractButton::clicked, this,
            &OtherLogsPage::onBtnCopyClicked);
    connect(ui->btnDelete, &QAbstractButton::clicked, this,
            &OtherLogsPage::onBtnDeleteClicked);
    connect(ui->btnClean, &QAbstractButton::clicked, this,
            &OtherLogsPage::onBtnCleanClicked);
    connect(ui->findButton, &QAbstractButton::clicked, this,
            &OtherLogsPage::onFindClicked);
    ui->tabWidget->tabBar()->hide();
    setControlsEnabled(false);

    m_watcher->setMatcher(std::move(filter));

    connect(m_watcher, &RecursiveFileSystemWatcher::filesChanged, this,
            &OtherLogsPage::populateSelectLogBox);

    auto* find_next_shortcut =
        new QShortcut(QKeySequence(QKeySequence::FindNext), this);
    connect(find_next_shortcut, &QShortcut::activated, this,
            &OtherLogsPage::findNextActivated);

    auto* find_previous_shortcut =
        new QShortcut(QKeySequence(QKeySequence::FindPrevious), this);
    connect(find_previous_shortcut, &QShortcut::activated, this,
            &OtherLogsPage::findPreviousActivated);

    connect(ui->searchBar, &QLineEdit::returnPressed, this,
            &OtherLogsPage::onFindClicked);
}

OtherLogsPage::~OtherLogsPage() = default;

void OtherLogsPage::focusSearch()
{
    findActivated();
}

QIcon OtherLogsPage::icon() const
{
    return APPLICATION->getThemedIcon(u"log"_s);
}

void OtherLogsPage::retranslate()
{
    ui->retranslateUi(this);
}

void OtherLogsPage::openedImpl()
{
    m_watcher->setRootDir(QDir::current().absoluteFilePath(m_path));
    if (m_needs_reload && !m_currentFile.isEmpty())
    {
        onBtnReloadClicked();
    }
    m_watcher->enable();
}
void OtherLogsPage::closedImpl()
{
    m_watcher->disable();
    ui->text->clear();
    m_needs_reload = !m_currentFile.isEmpty();
}

void OtherLogsPage::populateSelectLogBox()
{
    // Rebuilding the list changes the current item a few times. Without
    // blocking the signals, that would forget the selected file and load the
    // first one instead, every time any log file changes. When nothing is
    // selected yet, let it happen: that's how the first file gets shown.
    QSignalBlocker blocker(ui->selectLogBox);
    if (m_currentFile.isEmpty())
    {
        blocker.unblock();
    }
    const QPointer<OtherLogsPage> self(this);
    ui->selectLogBox->clear();
    ui->selectLogBox->addItems(m_watcher->files());
    if (!self)
    {
        return;
    }
    if (m_currentFile.isEmpty())
    {
        setControlsEnabled(false);
        ui->selectLogBox->setCurrentIndex(-1);
    }
    else
    {
        const int index = ui->selectLogBox->findText(m_currentFile);
        if (index != -1)
        {
            ui->selectLogBox->setCurrentIndex(index);
            setControlsEnabled(true);
        }
        else
        {
            // The selected file is gone
            m_currentFile = QString();
            m_needs_reload = false;
            ui->text->clear();
            ui->selectLogBox->setCurrentIndex(-1);
            setControlsEnabled(false);
        }
    }
}

void OtherLogsPage::onSelectLogChanged(const int index)
{
    QString file;
    if (index != -1)
    {
        file = ui->selectLogBox->itemText(index);
    }

    if (file.isEmpty() || !QFile::exists(FS::pathCombine(m_path, file)))
    {
        m_currentFile = QString();
        ui->text->clear();
        setControlsEnabled(false);
    }
    else
    {
        QPointer<OtherLogsPage> self(this);
        m_currentFile = file;
        onBtnReloadClicked();
        if (self && !m_currentFile.isEmpty())
        {
            setControlsEnabled(true);
        }
    }
}

void OtherLogsPage::onBtnReloadClicked()
{
    m_needs_reload = false;
    if (m_currentFile.isEmpty())
    {
        setControlsEnabled(false);
        return;
    }
    QFile file(FS::pathCombine(m_path, m_currentFile));
    if (!file.open(QFile::ReadOnly))
    {
        const QString failed_file = m_currentFile;
        m_currentFile = QString();
        ui->text->clear();
        setControlsEnabled(false);
        ui->btnReload->setEnabled(true);  // allow reload
        QMessageBox::critical(this, tr("Error"),
                              tr("Unable to open %1 for reading: %2")
                                  .arg(failed_file, file.errorString()));
    }
    else
    {
        ui->text->clear();

        constexpr qint64 max_file_size = 1024ll * 1024ll * 12ll;
        constexpr qsizetype max_content_bytes = 16 * 1024 * 1024;
        QString content;
        bool too_big = false;
        do
        {
            if (file.size() > max_file_size)
            {
                too_big = true;
                break;
            }
            QByteArray raw = file.read(max_file_size + 1);
            if (raw.size() > max_file_size)
            {
                QByteArray().swap(raw);
                too_big = true;
                break;
            }
            if (file.fileName().endsWith(".gz"_L1))
            {
                auto decompressed = GZip::unzip(raw, max_content_bytes);
                QByteArray().swap(raw);
                if (!decompressed)
                {
                    if (decompressed.error() ==
                        GZip::UnzipError::LimitExceeded)
                    {
                        too_big = true;
                    }
                    else
                    {
                        content = tr("The file (%1) is not readable.")
                                      .arg(file.fileName());
                    }
                    break;
                }
                content = QString::fromUtf8(decompressed.value());
            }
            else
            {
                content = QString::fromUtf8(raw);
                QByteArray().swap(raw);
            }
        } while (0);

        if (too_big)
        {
            showTooBig(file);
        }
        else
        {
            setPlainText(content);
        }
    }
}

void OtherLogsPage::setPlainText(const QString& text)
{
    ui->text->document()->setDefaultFont(GuiUtil::consoleFont());
    ui->text->setPlainText(text);
}

void OtherLogsPage::showTooBig(const QFile& file)
{
    setPlainText(tr("The file (%1) is too big. You may want to open it "
                    "in a viewer optimized "
                    "for large files.")
                     .arg(file.fileName()));
}

void OtherLogsPage::onBtnPasteClicked()
{
    GuiUtil::uploadPaste(ui->text->toPlainText(), this);
}

void OtherLogsPage::onBtnCopyClicked()
{
    GuiUtil::setClipboardText(ui->text->toPlainText());
}

void OtherLogsPage::onBtnDeleteClicked()
{
    if (m_currentFile.isEmpty())
    {
        setControlsEnabled(false);
        return;
    }
    if (QMessageBox::question(
            this, tr("Delete"),
            tr("Do you really want to delete %1?").arg(m_currentFile),
            QMessageBox::Yes, QMessageBox::No) == QMessageBox::No)
    {
        return;
    }
    QFile file(FS::pathCombine(m_path, m_currentFile));
    if (!file.remove())
    {
        QMessageBox::critical(this, tr("Error"),
                              tr("Unable to delete %1: %2")
                                  .arg(m_currentFile, file.errorString()));
    }
}

void OtherLogsPage::onBtnCleanClicked()
{
    const auto files_to_delete = m_watcher->files();
    if (files_to_delete.isEmpty())
    {
        return;
    }
    QPointer<OtherLogsPage> self(this);
    const int answer = showFileListMessageBox(
        this, QMessageBox::Question, tr("Clean up"),
        tr("Do you really want to delete these files?\n%1"),
        tr("Do you really want to delete all log files?"), files_to_delete,
        QMessageBox::Ok | QMessageBox::Cancel);
    if (!self || answer != QMessageBox::Ok)
    {
        return;
    }
    QStringList failed;
    for (const auto& item : std::as_const(files_to_delete))
    {
        QFile file(FS::pathCombine(m_path, item));
        if (!file.remove())
        {
            failed.push_back(item);
        }
    }
    if (!failed.empty())
    {
        showFileListMessageBox(
            this, QMessageBox::Critical, tr("Error"),
            tr("Couldn't delete some files:\n%1"),
            tr("Couldn't delete some files!"), failed, QMessageBox::Ok);
    }
}

void OtherLogsPage::setControlsEnabled(const bool enabled)
{
    ui->btnReload->setEnabled(enabled);
    ui->btnDelete->setEnabled(enabled);
    ui->btnCopy->setEnabled(enabled);
    ui->btnPaste->setEnabled(enabled);
    ui->text->setEnabled(enabled);
    ui->btnClean->setEnabled(enabled);
}

void OtherLogsPage::onFindClicked()
{
    const auto modifiers = QApplication::keyboardModifiers();
    const bool reverse = modifiers & Qt::ShiftModifier;
    ui->text->findNext(ui->searchBar->text(), reverse);
}

void OtherLogsPage::findNextActivated()
{
    ui->text->findNext(ui->searchBar->text(), false);
}

void OtherLogsPage::findPreviousActivated()
{
    ui->text->findNext(ui->searchBar->text(), true);
}

void OtherLogsPage::findActivated()
{
    // focus the search bar if it doesn't have focus
    if (!ui->searchBar->hasFocus())
    {
        ui->searchBar->setFocus();
        ui->searchBar->selectAll();
    }
}

#include "moc_OtherLogsPage.cpp"
