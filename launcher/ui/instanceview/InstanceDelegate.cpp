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
#include "Application.h"
#include "InstanceList.h"
#include "InstanceView.h"
#include "minecraft/MinecraftInstance.h"
#include "ui/themes/AssetColorSampler.h"
#include "ui/themes/ThemeUtils.h"

#include <QApplication>
#include <QBrush>
#include <QColor>
#include <QEvent>
#include <QIcon>
#include <QKeyEvent>
#include <QList>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QPixmap>
#include <QPointF>
#include <QRect>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStyle>
#include <QStyleOption>
#include <QTextEdit>
#include <QTextLayout>
#include <QTextOption>
#include <QtMath>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{
constexpr int k_instance_card_width = 104;
constexpr int k_instance_card_icon_size = 48;
constexpr int k_instance_card_top_pad = 8;
constexpr int k_instance_card_icon_text_gap = 5;
constexpr int k_instance_card_h_pad = 6;
constexpr int k_instance_card_bottom_pad = 6;

// Origin: Qt
void instanceCardTextLayout(QTextLayout& layout, int linewidth, qreal& height,
                            qreal& width)
{
    height = 0;
    width = 0;
    layout.beginLayout();
    while (true)
    {
        QTextLine line = layout.createLine();
        if (!line.isValid() || line.textLength() == 0)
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

QSize instanceCardTextSize(const QStyleOptionViewItem& option)
{
    QTextOption text_option;
    text_option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    QTextLayout text_layout;
    text_layout.setTextOption(text_option);
    text_layout.setFont(option.font);
    text_layout.setText(option.text);
    const int text_width = k_instance_card_width - 2 * k_instance_card_h_pad;
    qreal height = 0;
    qreal width_used = 0;
    instanceCardTextLayout(text_layout, text_width, height, width_used);
    return QSize(qCeil(width_used), qCeil(height));
}

void drawSquareBorder(QPainter* painter, const QRect& rect, const QColor& color,
                      int width = 1)
{
    if (rect.isEmpty() || !color.isValid() || color.alpha() == 0 || width <= 0)
    {
        return;
    }
    if (rect.width() <= width * 2 || rect.height() <= width * 2)
    {
        painter->fillRect(rect, color);
        return;
    }
    // Paint 4 non-overlapping edge strips strictly inside rect so the border
    // is never half-clipped by opt.rect at fractional/HiDPI scales and never
    // double-blends corners.
    painter->fillRect(rect.left(), rect.top(), rect.width(), width, color);
    painter->fillRect(rect.left(), rect.bottom() - width + 1, rect.width(),
                      width, color);
    painter->fillRect(rect.left(), rect.top() + width, width,
                      rect.height() - 2 * width, color);
    painter->fillRect(rect.right() - width + 1, rect.top() + width, width,
                      rect.height() - 2 * width, color);
}

void drawInstanceCardBackground(QPainter* painter,
                                const QStyleOptionViewItem& option,
                                QPalette::ColorGroup group,
                                const QColor& accent, bool highcontrast)
{
    const bool selected = option.state.testFlag(QStyle::State_Selected);
    const bool hovered = option.state.testFlag(QStyle::State_MouseOver);
    const bool focused = option.state.testFlag(QStyle::State_HasFocus);
    const bool active = group == QPalette::Active;
    const bool has_bg_image =
        option.widget && !option.widget->styleSheet().isEmpty();

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);

    if (highcontrast)
    {
        if (selected)
        {
            painter->fillRect(option.rect,
                              option.palette.brush(group, QPalette::Highlight));
            drawSquareBorder(
                painter, option.rect,
                option.palette.color(group, QPalette::HighlightedText));
        }
        else if (hovered)
        {
            painter->fillRect(option.rect,
                              option.palette.brush(group, QPalette::Window));
            drawSquareBorder(painter, option.rect,
                             option.palette.color(group, QPalette::Highlight));
        }
        else if (has_bg_image)
        {
            painter->fillRect(option.rect,
                              option.palette.brush(group, QPalette::Base));
            drawSquareBorder(painter, option.rect,
                             option.palette.color(group, QPalette::Mid));
        }
        else if (focused)
        {
            drawSquareBorder(painter, option.rect,
                             option.palette.color(group, QPalette::Highlight),
                             2);
        }
        painter->restore();
        return;
    }

    const bool dark = ThemeUtils::isDarkPalette(option.palette);
    const QColor base_bg = option.palette.color(group, QPalette::Base);
    const QColor text_fg = option.palette.color(group, QPalette::Text);

    if (selected)
    {
        QColor fill;
        QColor border;
        if (active)
        {
            const qreal mix_ratio =
                dark ? (hovered ? 0.20 : 0.16) : (hovered ? 0.16 : 0.12);
            fill = ThemeUtils::mixColors(base_bg, accent, mix_ratio);
            border = accent;
            border.setAlpha(dark ? 150 : 140);
        }
        else
        {
            const qreal mix_ratio = dark ? 0.08 : 0.06;
            fill = ThemeUtils::mixColors(base_bg, text_fg, mix_ratio);
            border = text_fg;
            border.setAlpha(dark ? 48 : 40);
        }
        if (has_bg_image)
        {
            fill.setAlpha(224);
        }
        painter->fillRect(option.rect, fill);
        drawSquareBorder(painter, option.rect, border);
    }
    else if (hovered)
    {
        QColor fill = has_bg_image
                          ? ThemeUtils::mixColors(base_bg, text_fg,
                                                  dark ? 0.08 : 0.06)
                          : text_fg;
        fill.setAlpha(has_bg_image ? 200 : (dark ? 16 : 12));
        painter->fillRect(option.rect, fill);
    }
    else if (has_bg_image)
    {
        QColor scrim = base_bg;
        scrim.setAlpha(168);
        painter->fillRect(option.rect, scrim);
    }

    if (!selected && focused)
    {
        QColor focus_ring = accent;
        focus_ring.setAlpha(180);
        drawSquareBorder(painter, option.rect, focus_ring);
    }

    painter->restore();
}

void drawInstanceProgressBar(QPainter* painter,
                             const QStyleOptionViewItem& option,
                             const QRect& iconrect, const QColor& accent,
                             int value, int maximum, bool highcontrast)
{
    if (maximum <= 0 || value < 0 || value >= maximum)
    {
        return;
    }

    const qreal percent = std::clamp<qreal>(
        static_cast<qreal>(value) / static_cast<qreal>(maximum), 0.0, 1.0);

    constexpr int bar_height = 4;
    const QRect track_rect(option.rect.left() + 10,
                           iconrect.bottom() - bar_height + 2,
                           qMax(12, option.rect.width() - 20), bar_height);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, false);

    const QColor base_bg = option.palette.color(QPalette::Base);
    const QColor text_fg = option.palette.color(QPalette::Text);
    QColor track_fill =
        highcontrast ? base_bg : ThemeUtils::mixColors(base_bg, text_fg, 0.22);
    if (!highcontrast)
    {
        track_fill.setAlpha(220);
    }
    QColor track_border = text_fg;
    track_border.setAlpha(highcontrast ? 255 : 55);

    painter->fillRect(track_rect, track_fill);
    drawSquareBorder(painter, track_rect, track_border);

    const int fill_width = qRound(track_rect.width() * percent);
    if (fill_width > 0)
    {
        const int clamped_final = qMin(fill_width, track_rect.width());
        const int fill_x = option.direction == Qt::RightToLeft
                               ? (track_rect.right() - clamped_final + 1)
                               : track_rect.left();
        const QRect fill_rect(fill_x, track_rect.top(), clamped_final,
                              bar_height);
        painter->fillRect(fill_rect, accent);
    }

    painter->restore();
}

void drawInstanceBadges(QPainter* painter, const QStyleOptionViewItem& option,
                        QPalette::ColorGroup group, MinecraftInstance* instance,
                        QIcon::Mode mode, QIcon::State state,
                        bool highcontrast)
{
    QList<QString> badge_icons;
    if (instance->isRunning())
    {
        badge_icons.append(u"status-running"_s);
    }
    else if (instance->hasCrashed() || instance->hasVersionBroken())
    {
        badge_icons.append(u"status-bad"_s);
    }
    if (instance->hasUpdateAvailable())
    {
        badge_icons.append(u"checkupdate"_s);
    }

    if (badge_icons.isEmpty())
    {
        return;
    }

    constexpr int badge_diameter = 18;
    constexpr int glyph_size = 12;
    constexpr int badge_margin = 4;
    constexpr int badge_gap = 3;

    const bool dark = ThemeUtils::isDarkPalette(option.palette);
    const QColor halo_bg = option.palette.color(group, QPalette::Base);
    QColor halo_border = option.palette.color(group, QPalette::Text);
    halo_border.setAlpha(highcontrast ? 255 : (dark ? 40 : 30));

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const bool rtl = option.direction == Qt::RightToLeft;
    for (int i = 0; i < badge_icons.size(); ++i)
    {
        const int x = rtl ? (option.rect.left() + badge_margin)
                          : (option.rect.right() - badge_margin -
                             badge_diameter + 1);
        const int y =
            option.rect.top() + badge_margin + i * (badge_diameter + badge_gap);
        const QRect badge_rect(x, y, badge_diameter, badge_diameter);

        QColor fill = halo_bg;
        if (!highcontrast)
        {
            fill.setAlpha(230);
        }
        painter->setBrush(fill);
        painter->setPen(QPen(halo_border, 1.0));
        painter->drawEllipse(QRectF(badge_rect).adjusted(0.5, 0.5, -0.5, -0.5));

        const QIcon icon = APPLICATION ? APPLICATION->getThemedIcon(badge_icons.at(i))
                                       : QIcon::fromTheme(badge_icons.at(i));
        const QRect glyph_rect(
            badge_rect.left() + (badge_diameter - glyph_size) / 2,
            badge_rect.top() + (badge_diameter - glyph_size) / 2, glyph_size,
            glyph_size);
        icon.paint(painter, glyph_rect, Qt::AlignCenter, mode, state);
    }

    painter->restore();
}
}  // namespace

ListViewDelegate::ListViewDelegate(QObject* parent)
    : QStyledItemDelegate(parent)
{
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

    QPalette::ColorGroup color_group = opt.state.testFlag(QStyle::State_Enabled)
                                           ? QPalette::Normal
                                           : QPalette::Disabled;
    if (color_group == QPalette::Normal &&
        !opt.state.testFlag(QStyle::State_Active))
    {
        color_group = QPalette::Inactive;
    }

    const bool high_contrast = ThemeUtils::isHighContrast();
    auto* instance = static_cast<MinecraftInstance*>(
        index.data(InstanceList::InstancePointerRole).value<void*>());

    QColor card_accent = ThemeUtils::paletteAccentColor(opt.palette, color_group);
    if (instance && !high_contrast && APPLICATION &&
        APPLICATION->isDynamicAccentEnabled())
    {
        const QString icon_key = instance->iconKey();
        const QColor raw_color = AssetColorSampler::cachedColorForIcon(
            u"instance:"_s + icon_key, opt.icon);
        if (raw_color.isValid())
        {
            card_accent =
                AssetColorSampler::tuneForPalette(raw_color, opt.palette)
                    .m_accent;
        }
    }

    // Draw full-tile rounded card background, hover, selection, and focus ring
    drawInstanceCardBackground(painter, opt, color_group, card_accent,
                               high_contrast);

    const QIcon::Mode icon_mode =
        opt.state.testFlag(QStyle::State_Enabled) ? QIcon::Normal
                                                  : QIcon::Disabled;
    const QIcon::State icon_state =
        opt.state.testFlag(QStyle::State_Open) ? QIcon::On : QIcon::Off;

    const QRect icon_box(
        opt.rect.left() + (opt.rect.width() - k_instance_card_icon_size) / 2,
        opt.rect.top() + k_instance_card_top_pad, k_instance_card_icon_size,
        k_instance_card_icon_size);

    // Draw the icon with crisp nearest-neighbor upscaling for small pixel art
    {
        const qreal dpr = painter->device()->devicePixelRatio();
        const QPixmap pixmap = ThemeUtils::renderCrispIconPixmap(
            opt.icon, icon_box.size(), dpr, icon_mode, icon_state);
        if (!pixmap.isNull())
        {
            const QSize pixmap_size = pixmap.deviceIndependentSize().toSize();
            const QRect target = QStyle::alignedRect(
                opt.direction, Qt::AlignCenter, pixmap_size, icon_box);
            painter->drawPixmap(target.topLeft(), pixmap);
        }
    }

    // Set text color (in high-contrast selected uses HighlightedText; normal
    // mode uses a soft card wash so Text keeps maximum readability)
    if (high_contrast && opt.state.testFlag(QStyle::State_Selected))
    {
        painter->setPen(
            opt.palette.color(color_group, QPalette::HighlightedText));
    }
    else
    {
        painter->setPen(opt.palette.color(color_group, QPalette::Text));
    }

    // Draw wrapped instance label
    QRect text_rect = opt.rect;
    text_rect.adjust(k_instance_card_h_pad,
                     k_instance_card_top_pad + k_instance_card_icon_size +
                         k_instance_card_icon_text_gap,
                     -k_instance_card_h_pad, -k_instance_card_bottom_pad);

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
    instanceCardTextLayout(text_layout, text_rect.width(), height, width);

    const QRect layout_rect = QStyle::alignedRect(
        opt.direction, opt.displayAlignment,
        QSize(text_rect.width(), qCeil(height)), text_rect);
    const QPointF position = layout_rect.topLeft();
    const int line_count = text_layout.lineCount();
    for (int i = 0; i < line_count; ++i)
    {
        const QTextLine line = text_layout.lineAt(i);
        line.draw(painter, position);
    }

    if (instance)
    {
        drawInstanceBadges(painter, opt, color_group, instance, icon_mode,
                           icon_state, high_contrast);
    }

    drawInstanceProgressBar(
        painter, opt, icon_box, card_accent,
        index.data(InstanceViewRoles::ProgressValueRole).toInt(),
        index.data(InstanceViewRoles::ProgressMaximumRole).toInt(),
        high_contrast);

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

    const QSize text_size = instanceCardTextSize(opt);
    const int height = k_instance_card_top_pad + k_instance_card_icon_size +
                       k_instance_card_icon_text_gap + text_size.height() +
                       k_instance_card_bottom_pad;
    return QSize(k_instance_card_width, height);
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
    QRect text_rect = option.rect;
    text_rect.adjust(
        k_instance_card_h_pad - 2,
        k_instance_card_top_pad + k_instance_card_icon_size +
            k_instance_card_icon_text_gap - 2,
        -(k_instance_card_h_pad - 2), -2);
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
