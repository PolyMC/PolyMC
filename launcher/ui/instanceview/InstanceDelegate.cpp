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
#include "rainbow.h"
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
constexpr int k_instance_card_width = 108;
constexpr int k_instance_card_icon_size = 48;
constexpr int k_instance_card_top_pad = 10;
constexpr int k_instance_card_icon_text_gap = 6;
constexpr int k_instance_card_h_pad = 6;
constexpr int k_instance_card_bottom_pad = 8;
constexpr qreal k_instance_card_radius = 8.0;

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

    const QRectF card_rect =
        QRectF(option.rect).adjusted(0.5, 0.5, -0.5, -0.5);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    if (highcontrast)
    {
        if (selected)
        {
            painter->setBrush(option.palette.brush(group, QPalette::Highlight));
            painter->setPen(
                QPen(option.palette.color(group, QPalette::HighlightedText),
                     1.5));
            painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                     k_instance_card_radius);
        }
        else if (hovered)
        {
            painter->setBrush(option.palette.brush(group, QPalette::Window));
            painter->setPen(
                QPen(option.palette.color(group, QPalette::Highlight), 1.5));
            painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                     k_instance_card_radius);
        }
        else if (has_bg_image)
        {
            painter->setBrush(option.palette.brush(group, QPalette::Base));
            painter->setPen(QPen(option.palette.color(group, QPalette::Mid), 1.0));
            painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                     k_instance_card_radius);
        }

        if (focused)
        {
            const QColor focus_color =
                selected
                    ? option.palette.color(group, QPalette::HighlightedText)
                    : option.palette.color(group, QPalette::Highlight);
            painter->setBrush(Qt::NoBrush);
            painter->setPen(QPen(focus_color, 2.0));
            painter->drawRoundedRect(card_rect.adjusted(2.0, 2.0, -2.0, -2.0),
                                     k_instance_card_radius - 1.5,
                                     k_instance_card_radius - 1.5);
        }
        painter->restore();
        return;
    }

    const bool dark = ThemeUtils::isDarkPalette(option.palette);
    const QColor base_bg = option.palette.color(group, QPalette::Base);
    const QColor text_fg = option.palette.color(group, QPalette::Text);

    if (selected)
    {
        const qreal mix_ratio =
            dark ? (active ? 0.22 : 0.14) : (active ? 0.16 : 0.10);
        QColor fill = Rainbow::mix(base_bg, accent, mix_ratio);
        if (has_bg_image)
        {
            fill.setAlpha(232);
        }
        QColor border = accent;
        border.setAlpha(active ? 225 : 130);
        painter->setBrush(fill);
        painter->setPen(QPen(border, 1.5));
        painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                 k_instance_card_radius);
    }
    else if (hovered)
    {
        const qreal mix_ratio = dark ? 0.11 : 0.08;
        QColor fill = Rainbow::mix(base_bg, accent, mix_ratio);
        if (has_bg_image)
        {
            fill.setAlpha(212);
        }
        QColor border = accent;
        border.setAlpha(dark ? 96 : 84);
        painter->setBrush(fill);
        painter->setPen(QPen(border, 1.0));
        painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                 k_instance_card_radius);
    }
    else if (has_bg_image)
    {
        QColor scrim = base_bg;
        scrim.setAlpha(186);
        QColor border = text_fg;
        border.setAlpha(dark ? 32 : 24);
        painter->setBrush(scrim);
        painter->setPen(QPen(border, 1.0));
        painter->drawRoundedRect(card_rect, k_instance_card_radius,
                                 k_instance_card_radius);
    }

    if (focused)
    {
        QColor focus_ring = accent;
        focus_ring.setAlpha(selected ? 255 : 205);
        painter->setBrush(Qt::NoBrush);
        painter->setPen(QPen(focus_ring, 1.5));
        const qreal inset = selected ? 2.0 : 1.0;
        painter->drawRoundedRect(
            card_rect.adjusted(inset, inset, -inset, -inset),
            k_instance_card_radius - inset * 0.5,
            k_instance_card_radius - inset * 0.5);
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

    const qreal percent = std::clamp(
        static_cast<qreal>(value) / static_cast<qreal>(maximum), qreal(0.0),
        qreal(1.0));

    constexpr qreal bar_height = 5.0;
    constexpr qreal bar_radius = 2.5;
    const QRectF track_rect(option.rect.left() + 10.0,
                            iconrect.bottom() - bar_height + 2.0,
                            qMax(qreal(12.0), option.rect.width() - 20.0),
                            bar_height);

    painter->save();
    painter->setRenderHint(QPainter::Antialiasing, true);

    const QColor base_bg = option.palette.color(QPalette::Base);
    const QColor text_fg = option.palette.color(QPalette::Text);
    QColor track_fill =
        highcontrast ? base_bg : Rainbow::mix(base_bg, text_fg, 0.22);
    if (!highcontrast)
    {
        track_fill.setAlpha(220);
    }
    QColor track_border = text_fg;
    track_border.setAlpha(highcontrast ? 255 : 55);

    painter->setBrush(track_fill);
    painter->setPen(QPen(track_border, 0.75));
    painter->drawRoundedRect(track_rect, bar_radius, bar_radius);

    const qreal fill_width = track_rect.width() * percent;
    if (fill_width > 1.0)
    {
        const qreal clamped_w = qMax(fill_width, bar_height);
        const qreal clamped_final = qMin(clamped_w, track_rect.width());
        const qreal fill_x = option.direction == Qt::RightToLeft
                                 ? (track_rect.right() - clamped_final)
                                 : track_rect.left();
        const QRectF fill_rect(fill_x, track_rect.top(), clamped_final,
                               bar_height);
        painter->setPen(Qt::NoPen);
        painter->setBrush(accent);
        painter->drawRoundedRect(fill_rect, bar_radius, bar_radius);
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

    constexpr int badge_diameter = 20;
    constexpr int glyph_size = 13;
    constexpr int badge_margin = 5;
    constexpr int badge_gap = 3;

    const bool dark = ThemeUtils::isDarkPalette(option.palette);
    const QColor halo_bg = option.palette.color(group, QPalette::Base);
    QColor halo_border = option.palette.color(group, QPalette::Text);
    halo_border.setAlpha(highcontrast ? 255 : (dark ? 52 : 40));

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
