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

#include "InstanceDelegate.h"
#include <QPainter>
#include <QTextOption>
#include <QTextLayout>
#include <QApplication>
#include <QtMath>
#include <QBrush>
#include <QColor>
#include <QEvent>
#include <QKeyEvent>
#include <QList>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStyle>
#include <QStyleOption>

#include "InstanceView.h"
#include "InstanceList.h"
#include "minecraft/MinecraftInstance.h"
#include <QIcon>
#include <QTextEdit>

using namespace Qt::StringLiterals;

// Origin: Qt
static void viewItemTextLayout(QTextLayout& layout, int linewidth,
                               qreal& height, qreal& width)
{
    height = 0;
    width = 0;
    layout.beginLayout();
    while (true)
    {
        QTextLine line = layout.createLine();
        if (!line.isValid())
        {
            break;
        }
        if (line.textLength() == 0)
        {
            break;
        }
        line.setLineWidth(linewidth);
        line.setPosition(QPointF(0, height));
        height += line.height();
        width = qMax(width, line.naturalTextWidth());
    }
    layout.endLayout();
}

ListViewDelegate::ListViewDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
{
}

void drawSelectionRect(QPainter* painter, const QStyleOptionViewItem& option,
                       const QRect& rect)
{
    if (option.state & QStyle::State_Selected)
    {
        painter->fillRect(rect, option.palette.brush(QPalette::Highlight));
    }
    else
    {
        QColor background_color = option.palette.color(QPalette::Window);
        background_color.setAlpha(160);
        painter->fillRect(rect, QBrush(background_color));
    }
}

// TODO this can be made a lot prettier
void drawProgressOverlay(QPainter* painter, const QStyleOptionViewItem& option,
                         const int value, const int maximum)
{
    if (maximum == 0 || value == maximum)
    {
        return;
    }

    painter->save();

    const qreal percent = (qreal)value / (qreal)maximum;
    QColor color = option.palette.color(QPalette::Dark);
    color.setAlphaF(0.70f);
    painter->setBrush(color);
    painter->setPen(QPen(QBrush(), 0));
    painter->drawPie(option.rect, 90 * 16, -percent * 360 * 16);

    painter->restore();
}

void drawBadges(QPainter* painter, const QStyleOptionViewItem& option,
                MinecraftInstance* instance, QIcon::Mode mode,
                QIcon::State state)
{
    QList<QString> pixmaps;
    if (instance->isRunning())
    {
        pixmaps.append(u"status-running"_s);
    }
    else if (instance->hasCrashed() || instance->hasVersionBroken())
    {
        pixmaps.append(u"status-bad"_s);
    }
    if (instance->hasUpdateAvailable())
    {
        pixmaps.append(u"checkupdate"_s);
    }

    if (pixmaps.isEmpty())
    {
        return;
    }

    constexpr int item_side = 24;
    constexpr int spacing = 1;
    const int items_per_row =
        qMax(1, qFloor(double(option.rect.width() + spacing) /
                       double(item_side + spacing)));
    const int rows = qCeil((double)pixmaps.size() / (double)items_per_row);
    int icon_index = 0;
    painter->save();
    painter->translate(option.rect.topLeft());
    for (int y = 0; y < rows && icon_index < pixmaps.size(); ++y)
    {
        for (int x = 0; x < items_per_row && icon_index < pixmaps.size(); ++x)
        {
            // FIXME: inject this.
            const auto icon = QIcon::fromTheme(pixmaps.at(icon_index++));
            const QRect badge_rect(option.rect.width() - (x + 1) * item_side -
                                       x * spacing,
                                   y * (item_side + spacing), item_side,
                                   item_side);
            icon.paint(painter, badge_rect, Qt::AlignCenter, mode, state);
        }
    }
    painter->restore();
}

static QSize viewItemTextSize(const QStyleOptionViewItem* option)
{
    const QStyle* style =
        option->widget ? option->widget->style() : QApplication::style();
    QTextOption text_option;
    text_option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout text_layout;
    text_layout.setTextOption(text_option);
    text_layout.setFont(option->font);
    text_layout.setText(option->text);
    const int text_margin = style->pixelMetric(QStyle::PM_FocusFrameHMargin,
                                               option, option->widget) +
                            1;
    const QRect bounds(0, 0, 100 - 2 * text_margin, 600);
    qreal height = 0;
    qreal width_used = 0;
    viewItemTextLayout(text_layout, bounds.width(), height, width_used);
    const QSize size(qCeil(width_used), qCeil(height));
    return QSize(size.width() + 2 * text_margin, size.height());
}

void ListViewDelegate::paint(QPainter* painter,
                             const QStyleOptionViewItem& option,
                             const QModelIndex& index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    painter->save();
    painter->setClipRect(opt.rect);

    opt.features |= QStyleOptionViewItem::WrapText;
    opt.text = index.data().toString();
    opt.textElideMode = Qt::ElideRight;
    opt.displayAlignment = Qt::AlignTop | Qt::AlignHCenter;

    const QStyle* style =
        opt.widget ? opt.widget->style() : QApplication::style();

    // const int icon_size = style->pixelMetric(QStyle::PM_IconViewIconSize);
    const int icon_size = 48;
    const int text_margin =
        style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, opt.widget) +
        1;
    QRect text_rect = opt.rect;
    QRect text_highlight_rect = text_rect;
    // clip the decoration on top, remove width padding
    text_rect.adjust(text_margin, icon_size + text_margin + 5, -text_margin, 0);

    text_highlight_rect.adjust(0, icon_size + 5, 0, 0);

    // draw background
    drawSelectionRect(painter, opt, text_highlight_rect);

    // icon mode and state, also used for badges
    QIcon::Mode mode = QIcon::Normal;
    if (!(opt.state & QStyle::State_Enabled))
    {
        mode = QIcon::Disabled;
    }
    else if (opt.state & QStyle::State_Selected)
    {
        mode = QIcon::Selected;
    }
    const QIcon::State state =
        opt.state & QStyle::State_Open ? QIcon::On : QIcon::Off;

    // draw the icon
    {
        QRect icon_box = opt.rect;
        icon_box.setHeight(icon_size);
        const qreal dpr = painter->device()->devicePixelRatio();
        const QPixmap pixmap =
            opt.icon.pixmap(icon_box.size(), dpr, mode, state);
        if (!pixmap.isNull())
        {
            const QSize pixmap_size = pixmap.deviceIndependentSize().toSize();
            const QRect target = QStyle::alignedRect(
                opt.direction, Qt::AlignCenter, pixmap_size, icon_box);
            painter->drawPixmap(target.topLeft(), pixmap);
        }
    }
    // set the text colors
    QPalette::ColorGroup color_group = opt.state & QStyle::State_Enabled
                                           ? QPalette::Normal
                                           : QPalette::Disabled;
    if (color_group == QPalette::Normal && !(opt.state & QStyle::State_Active))
    {
        color_group = QPalette::Inactive;
    }
    if (opt.state & QStyle::State_Selected)
    {
        painter->setPen(
            opt.palette.color(color_group, QPalette::HighlightedText));
    }
    else
    {
        painter->setPen(opt.palette.color(color_group, QPalette::Text));
    }

    // draw the text
    QTextOption text_option;
    text_option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    text_option.setTextDirection(opt.direction);
    text_option.setAlignment(
        QStyle::visualAlignment(opt.direction, opt.displayAlignment));
    QTextLayout text_layout;
    text_layout.setTextOption(text_option);
    text_layout.setFont(opt.font);
    text_layout.setText(opt.text);

    qreal width = 0;
    qreal height = 0;
    viewItemTextLayout(text_layout, text_rect.width(), height, width);

    const int line_count = text_layout.lineCount();

    const QRect layout_rect =
        QStyle::alignedRect(opt.direction, opt.displayAlignment,
                            QSize(text_rect.width(), int(height)), text_rect);
    const QPointF position = layout_rect.topLeft();
    for (int i = 0; i < line_count; ++i)
    {
        const QTextLine line = text_layout.lineAt(i);
        line.draw(painter, position);
    }

    // FIXME: this really has no business of being here. Make generic.
    auto* instance = static_cast<MinecraftInstance*>(
        index.data(InstanceList::InstancePointerRole).value<void*>());
    if (instance)
    {
        drawBadges(painter, opt, instance, mode, state);
    }

    drawProgressOverlay(
        painter, opt, index.data(InstanceViewRoles::ProgressValueRole).toInt(),
        index.data(InstanceViewRoles::ProgressMaximumRole).toInt());

    painter->restore();
}

QSize ListViewDelegate::sizeHint(const QStyleOptionViewItem& option,
                                 const QModelIndex& index) const
{
    QStyleOptionViewItem opt = option;
    initStyleOption(&opt, index);
    opt.features |= QStyleOptionViewItem::WrapText;
    opt.text = index.data().toString();
    opt.textElideMode = Qt::ElideRight;
    opt.displayAlignment = Qt::AlignTop | Qt::AlignHCenter;

    const QStyle* style =
        opt.widget ? opt.widget->style() : QApplication::style();
    const int text_margin =
        style->pixelMetric(QStyle::PM_FocusFrameHMargin, &option, opt.widget) +
        1;
    int height =
        48 + text_margin * 2 + 5;  // TODO: turn constants into variables
    const QSize text_size = viewItemTextSize(&opt);
    height += text_size.height();
    // FIXME: maybe the icon items could scale and keep proportions?
    return QSize(100, height);
}

class NoReturnTextEdit : public QTextEdit
{
    Q_OBJECT
public:
    explicit NoReturnTextEdit(QWidget* parent) : QTextEdit(parent)
    {
        setTextInteractionFlags(Qt::TextEditorInteraction);
        setHorizontalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarPolicy::ScrollBarAlwaysOff);
    }
    bool event(QEvent* event) override
    {
        const auto event_type = event->type();
        if (event_type == QEvent::KeyPress || event_type == QEvent::KeyRelease)
        {
            const auto* key_event = static_cast<QKeyEvent*>(event);
            const auto key = key_event->key();
            if ((key == Qt::Key_Return || key == Qt::Key_Enter) &&
                event_type == QEvent::KeyPress)
            {
                Q_EMIT editingDone();
                return true;
            }
            if (key == Qt::Key_Tab)
            {
                return true;
            }
        }
        return QTextEdit::event(event);
    }
Q_SIGNALS:
    void editingDone();
};

void ListViewDelegate::updateEditorGeometry(QWidget* editor,
                                            const QStyleOptionViewItem& option,
                                            const QModelIndex& /*index*/) const
{
    const int icon_size = 48;
    QRect text_rect = option.rect;
    // QStyle *style = option.widget ? option.widget->style() :
    // QApplication::style();
    text_rect.adjust(0, icon_size + 5, 0, 0);
    editor->setGeometry(text_rect);
}

void ListViewDelegate::setEditorData(QWidget* editor,
                                     const QModelIndex& index) const
{
    const QString text = index.data(Qt::EditRole).toString();
    QTextEdit* text_edit = qobject_cast<NoReturnTextEdit*>(editor);
    text_edit->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
    text_edit->append(text);
    text_edit->selectAll();
    text_edit->document()->clearUndoRedoStacks();
}

void ListViewDelegate::setModelData(QWidget* editor, QAbstractItemModel* model,
                                    const QModelIndex& index) const
{
    const QTextEdit* text_edit = qobject_cast<NoReturnTextEdit*>(editor);
    QString text = text_edit->toPlainText();
    text.replace(QChar(u'\n'), QChar(u' '));
    text = text.trimmed();
    // Prevent instance names longer than 128 chars
    text.truncate(128);
    if (text.size() != 0)
    {
        model->setData(index, text);
    }
}

QWidget* ListViewDelegate::createEditor(QWidget* parent,
                                        const QStyleOptionViewItem& /*option*/,
                                        const QModelIndex& /*index*/) const
{
    auto* editor = new NoReturnTextEdit(parent);
    connect(editor, &NoReturnTextEdit::editingDone, this,
            &ListViewDelegate::editingDone);
    return editor;
}

void ListViewDelegate::editingDone()
{
    NoReturnTextEdit* editor = qobject_cast<NoReturnTextEdit*>(sender());
    Q_EMIT commitData(editor);
    Q_EMIT closeEditor(editor);
}

#include "InstanceDelegate.moc"

#include "moc_InstanceDelegate.cpp"
