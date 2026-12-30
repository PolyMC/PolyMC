#include "ProjectItem.h"

#include "Common.h"

#include <QPainter>
#include <QStyle>
#include <QPoint>
#include <QRect>
#include <QFontMetrics>
#include <QTextOption>
#include <QTextLayout>

using namespace Qt::StringLiterals;

namespace
{
void bumpTitleFontSize(QFont& font)
{
    if (font.pointSize() > 0)
    {
        font.setPointSize(font.pointSize() + 2);
    }
    else if (font.pixelSize() > 0)
    {
        font.setPixelSize(font.pixelSize() + 2);
    }
}
}  // namespace

ProjectItemDelegate::ProjectItemDelegate(QWidget* parent)
    : QStyledItemDelegate(parent)
{
}

void ProjectItemDelegate::paint(QPainter* painter,
                                const QStyleOptionViewItem& option,
                                const QModelIndex& index) const
{
    painter->save();

    QStyleOptionViewItem style_option(option);
    initStyleOption(&style_option, index);

    QRect rect = style_option.rect;

    if (style_option.state & QStyle::State_Selected)
    {
        painter->fillRect(rect, style_option.palette.highlight());
        painter->setPen(style_option.palette.highlightedText().color());
    }
    else if (style_option.state & QStyle::State_MouseOver)
    {
        painter->fillRect(rect, style_option.palette.window());
    }

    // The default icon size will be a square (and height is usually the lower
    // value).
    int icon_width = rect.height();
    int icon_height = rect.height();
    int icon_x_margin = (rect.height() - icon_width) / 2;
    int icon_y_margin = (rect.height() - icon_height) / 2;

    if (!style_option.icon.isNull())
    {  // Icon painting
        const QSize icon_size = style_option.decorationSize;
        const int raw_width = icon_size.width();
        const int raw_height = icon_size.height();
        const float desired_size = static_cast<float>(rect.height() - 10);

        if (raw_width > 0 && raw_height > 0 && desired_size > 0.0f)
        {
            const float scale_ratio =
                raw_width > raw_height
                    ? desired_size / static_cast<float>(raw_width)
                    : desired_size / static_cast<float>(raw_height);

            icon_width =
                static_cast<int>(static_cast<float>(raw_width) * scale_ratio);
            icon_height =
                static_cast<int>(static_cast<float>(raw_height) * scale_ratio);

            icon_x_margin = (rect.height() - icon_width) / 2;
            icon_y_margin = (rect.height() - icon_height) / 2;

            // Prevent 'scaling null pixmap' warnings
            if (icon_width > 0 && icon_height > 0)
            {
                // Centralize icon with a margin to separate from the other
                // elements
                const int icon_x = rect.x() + icon_x_margin;
                const int icon_y = rect.y() + icon_y_margin;
                style_option.icon.paint(painter, icon_x, icon_y, icon_width,
                                        icon_height);
            }
        }
    }

    // Change the rect so that further painting is easier
    rect.setTopLeft(
        QPoint(rect.x() + icon_width + 2 * icon_x_margin, rect.y() + 4));

    {  // Title painting
        const auto title =
            index.data(static_cast<int>(UserDataTypes::TITLE)).toString();

        painter->save();

        auto font = style_option.font;
        if (index.data(static_cast<int>(UserDataTypes::SELECTED)).toBool())
        {
            // Set nice font
            font.setBold(true);
            font.setUnderline(true);
        }

        bumpTitleFontSize(font);
        painter->setFont(font);

        const QFontMetrics font_metrics{font};

        const QRect title_rect(
            rect.topLeft() +
                QPoint(0, font_metrics.ascent() - font_metrics.height()),
            QSize(rect.width(), font_metrics.height()));
        // On the top, aligned to the left after the icon
        painter->drawText(title_rect, title, QTextOption(Qt::AlignTop));
        painter->restore();

        // Change the rect again so it takes up the space below the title text
        rect.setTop(title_rect.bottom());
    }

    {  // Description painting
        auto description =
            index.data(static_cast<int>(UserDataTypes::DESCRIPTION)).toString();

        QTextLayout text_layout(description, style_option.font);

        qreal height = 0;
        const auto cut_text =
            viewItemTextLayout(text_layout, rect.size(), height);

        description = cut_text.join(u"\n"_s);

        const QRect description_rect = rect;
        painter->drawText(description_rect, Qt::TextWordWrap, description);
    }

    painter->restore();
}

QSize ProjectItemDelegate::sizeHint(const QStyleOptionViewItem& option,
                                    const QModelIndex& index) const
{
    int height = 0;

    // 2px spacing between top and title
    height += 2;
    {  // Ensure enough space for one line with the title font
        auto font = option.font;
        if (index.data(static_cast<int>(UserDataTypes::SELECTED)).toBool())
        {
            font.setBold(true);
            font.setUnderline(true);
        }

        bumpTitleFontSize(font);

        // Ensure enough space for the title
        height += QFontMetrics{font}.height();
    }

    // Ensure enough space for 2 lines of description text
    height += QFontMetrics{option.font}.lineSpacing() * 2;

    const QSize index_size_hint = index.data(Qt::SizeHintRole).toSize();

    if (index_size_hint.isValid())
    {
        const int hint_height = index_size_hint.height();
        return QSize(index_size_hint.width(), qMax(hint_height, height));
    }

    return QSize(0, height);
}

#include "moc_ProjectItem.cpp"
