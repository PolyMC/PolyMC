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

#include "LogView.h"
#include <QTextBlock>
#include <QScrollBar>
#include <QAbstractItemModel>
#include <QTextOption>
#include <QTextCursor>
#include <QTextDocument>
#include <QChar>
#include <QColor>
#include <QFont>

LogView::LogView(QWidget* parent) : QPlainTextEdit(parent)
{
    setUndoRedoEnabled(false);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    m_defaultFormat = currentCharFormat();
}

void LogView::setWordWrap(bool wrapping)
{
    if (wrapping)
    {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setLineWrapMode(QPlainTextEdit::WidgetWidth);
    }
    else
    {
        setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
        setLineWrapMode(QPlainTextEdit::NoWrap);
    }
}

void LogView::setModel(QAbstractItemModel* model)
{
    if (m_model)
    {
        disconnect(m_model, &QAbstractItemModel::modelReset, this,
                   &LogView::repopulate);
        disconnect(m_model, &QAbstractItemModel::rowsInserted, this,
                   &LogView::rowsInserted);
        disconnect(m_model, &QAbstractItemModel::rowsAboutToBeInserted, this,
                   &LogView::rowsAboutToBeInserted);
        disconnect(m_model, &QAbstractItemModel::rowsRemoved, this,
                   &LogView::rowsRemoved);
    }
    m_model = model;
    if (m_model)
    {
        connect(m_model, &QAbstractItemModel::modelReset, this,
                &LogView::repopulate);
        connect(m_model, &QAbstractItemModel::rowsInserted, this,
                &LogView::rowsInserted);
        connect(m_model, &QAbstractItemModel::rowsAboutToBeInserted, this,
                &LogView::rowsAboutToBeInserted);
        connect(m_model, &QAbstractItemModel::rowsRemoved, this,
                &LogView::rowsRemoved);
        connect(m_model, &QAbstractItemModel::destroyed, this,
                &LogView::modelDestroyed);
    }
    repopulate();
}

QAbstractItemModel* LogView::model() const
{
    return m_model;
}

void LogView::modelDestroyed(QObject* model)
{
    if (m_model == model)
    {
        setModel(nullptr);
    }
}

void LogView::repopulate()
{
    document()->clear();
    if (!m_model)
    {
        return;
    }
    rowsInserted(QModelIndex(), 0, m_model->rowCount() - 1);
}

void LogView::rowsAboutToBeInserted(const QModelIndex& /*parent*/,
                                    int /*first*/, int /*last*/)
{
    const QScrollBar* scroll_bar = verticalScrollBar();
    const int max_value = scroll_bar->maximum();
    const int current_value = scroll_bar->value();
    if (m_scroll)
    {
        m_scroll = (max_value - current_value) <= 1;
    }
    else
    {
        m_scroll = current_value == max_value;
    }
}

void LogView::rowsInserted(const QModelIndex& parent, int first, int last)
{
    if (!m_model || first > last)
    {
        return;
    }

    QTextCursor work_cursor(document());
    work_cursor.movePosition(QTextCursor::End);
    work_cursor.beginEditBlock();
    for (int row = first; row <= last; row++)
    {
        const auto index = m_model->index(row, 0, parent);
        auto text = m_model->data(index, Qt::DisplayRole).toString();
        // Keep every row in a single block: inserting a '\n' starts a new
        // block, which would make rowsRemoved() remove only part of a row. A
        // line separator still shows as a line break.
        text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
        for (const QChar character :
             {QChar(u'\n'), QChar(u'\r'), QChar(QChar::ParagraphSeparator),
              QChar(0xFDD0), QChar(0xFDD1)})
        {
            text.replace(character, QChar::LineSeparator);
        }
        QTextCharFormat format(m_defaultFormat);
        const auto font = m_model->data(index, Qt::FontRole);
        if (font.isValid())
        {
            format.setFont(font.value<QFont>());
        }
        const auto foreground = m_model->data(index, Qt::ForegroundRole);
        if (foreground.isValid())
        {
            format.setForeground(foreground.value<QColor>());
        }
        const auto background = m_model->data(index, Qt::BackgroundRole);
        if (background.isValid())
        {
            format.setBackground(background.value<QColor>());
        }
        work_cursor.insertText(text, format);
        work_cursor.insertBlock();
    }
    work_cursor.endEditBlock();
    if (m_scroll && !m_scrolling)
    {
        m_scrolling = true;
        QMetaObject::invokeMethod(this, &LogView::scrollToBottom,
                                  Qt::QueuedConnection);
    }
}

void LogView::rowsRemoved(const QModelIndex& /*parent*/, int first, int last)
{
    // The log model drops its oldest lines once it is full. Every row is one
    // block of the document (see rowsInserted()), so drop the same blocks,
    // otherwise the document keeps growing forever.
    const auto* text_document = document();
    const auto first_block = text_document->findBlockByNumber(first);
    const auto last_block = text_document->findBlockByNumber(last);
    if (!first_block.isValid() || !last_block.isValid())
    {
        return;
    }
    QTextCursor cursor(first_block);
    const auto next_block = last_block.next();
    const int end_position =
        next_block.isValid()
            ? next_block.position()
            : last_block.position() + last_block.length() - 1;
    cursor.setPosition(end_position, QTextCursor::KeepAnchor);
    cursor.removeSelectedText();
}

void LogView::scrollToBottom()
{
    m_scrolling = false;
    verticalScrollBar()->setSliderPosition(verticalScrollBar()->maximum());
}

void LogView::findNext(const QString& what, bool reverse)
{
    QTextDocument::FindFlags flags;
    if (reverse)
    {
        flags |= QTextDocument::FindBackward;
    }

    // initial search; wrap and search again if not found
    if (!find(what, flags))
    {
        auto cursor = textCursor();
        cursor.movePosition(reverse ? QTextCursor::End : QTextCursor::Start);
        setTextCursor(cursor);
        find(what, flags);
    }
}

#include "moc_LogView.cpp"
