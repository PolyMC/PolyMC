// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 flowln <flowlnlnln@gmail.com>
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

#include <QChar>
#include <QImage>
#include <QLabel>
#include <QList>
#include <QMessageBox>
#include <QUrl>

#include "InfoFrame.h"
#include "ui_InfoFrame.h"

#include "minecraft/mod/Resource.h"
#include "ui/dialogs/CustomMessageBox.h"

#include <array>

using namespace Qt::StringLiterals;

namespace
{
QPixmap decodeResourcePixmap(const QByteArray& data, QSize size)
{
    if (data.isEmpty())
    {
        return {};
    }
    QImage image = QImage::fromData(data);
    if (image.isNull())
    {
        return {};
    }
    constexpr QSize max_size(128, 128);
    if (image.width() > max_size.width() || image.height() > max_size.height())
    {
        image = image.scaled(max_size, Qt::KeepAspectRatio,
                             Qt::SmoothTransformation);
    }
    const QPixmap pixmap = QPixmap::fromImage(image);
    if (size.isNull())
    {
        return pixmap;
    }
    return pixmap.scaled(size);
}

// https://minecraft.wiki/w/Formatting_codes#Color_codes
QLatin1StringView colorCodeToHex(QChar code)
{
    static constexpr std::array<std::pair<char16_t, QLatin1StringView>, 16>
        k_colors = {{
            {u'0', "#000000"_L1},
            {u'1', "#0000AA"_L1},
            {u'2', "#00AA00"_L1},
            {u'3', "#00AAAA"_L1},
            {u'4', "#AA0000"_L1},
            {u'5', "#AA00AA"_L1},
            {u'6', "#FFAA00"_L1},
            {u'7', "#AAAAAA"_L1},
            {u'8', "#555555"_L1},
            {u'9', "#5555FF"_L1},
            {u'a', "#55FF55"_L1},
            {u'b', "#55FFFF"_L1},
            {u'c', "#FF5555"_L1},
            {u'd', "#FF55FF"_L1},
            {u'e', "#FFFF55"_L1},
            {u'f', "#FFFFFF"_L1},
        }};
    const char16_t ch = code.unicode();
    for (const auto& [key, hex] : k_colors)
    {
        if (key == ch)
        {
            return hex;
        }
    }
    return {};
}

// https://minecraft.wiki/w/Formatting_codes#Formatting_codes
QLatin1String formattingCodeToTag(QChar code)
{
    switch (code.unicode())
    {
        case 'l':
            return QLatin1String("b");
        case 'm':
            return QLatin1String("s");
        case 'n':
            return QLatin1String("u");
        case 'o':
            return QLatin1String("i");
        default:
            return QLatin1String();
    }
}

void appendHtmlEscapedChar(QString& out, QChar c)
{
    switch (c.unicode())
    {
        case '&':
            out += QStringLiteral("&amp;");
            break;
        case '<':
            out += QStringLiteral("&lt;");
            break;
        case '>':
            out += QStringLiteral("&gt;");
            break;
        case '"':
            out += QStringLiteral("&quot;");
            break;
        case '\n':
            out += QStringLiteral("<br>");
            break;
        default:
            out += c;
            break;
    }
}

QString collapseDescription(const QString& text)
{
    const QString trimmed_text = text.trimmed();
    bool prev_was_newline = false;
    const QChar newline(u'\n');
    QString collapsed_text;
    collapsed_text.reserve(trimmed_text.size());
    for (const QChar& c : trimmed_text)
    {
        if (c == newline && prev_was_newline)
        {
            continue;
        }
        prev_was_newline = (c == newline);
        collapsed_text += c;
    }
    return collapsed_text;
}

QString truncateMinecraftText(const QString& input, int limit, bool* truncated)
{
    QString result;
    result.reserve(qMin(input.size(), limit + 32));
    int visible_chars = 0;
    for (int i = 0; i < input.size(); ++i)
    {
        if (input[i] == u'§' && i + 1 < input.size())
        {
            result += input[i];
            result += input[i + 1];
            ++i;
            continue;
        }
        if (visible_chars >= limit)
        {
            if (truncated)
            {
                *truncated = true;
            }
            return result;
        }
        result += input[i];
        ++visible_chars;
    }
    if (truncated)
    {
        *truncated = false;
    }
    return result;
}
}  // namespace

InfoFrame::InfoFrame(QWidget* parent) : QFrame(parent), ui(std::make_unique<Ui::InfoFrame>())
{
    ui->setupUi(this);
    ui->descriptionLabel->setHidden(true);
    ui->nameLabel->setHidden(true);
    updateHiddenState();
}

InfoFrame::~InfoFrame() = default;

void InfoFrame::updateWithResource(Resource* resource)
{
    if (!resource || (resource->hidesFolderInfo() &&
                      resource->type() == ResourceType::FOLDER))
    {
        clear();
        return;
    }

    if (resource->usesColorCodedMetadata())
    {
        setName(renderColorCodes(resource->name()));
        setDescriptionImpl(resource->description(), true);
        setImage(decodeResourcePixmap(resource->imageData(), {64, 64}));
        return;
    }

    const QString name =
        resource->name().isEmpty() ? resource->internal_id() : resource->name();
    const QString escaped_name = name.toHtmlEscaped();
    const QUrl home_url(resource->homeurl());
    const bool valid_home_url =
        home_url.isValid() &&
        (home_url.scheme().compare("http"_L1, Qt::CaseInsensitive) == 0 ||
         home_url.scheme().compare("https"_L1, Qt::CaseInsensitive) == 0);
    QString text;
    if (!valid_home_url)
    {
        text = escaped_name;
    }
    else
    {
        text = QStringLiteral("<a href=\"") +
               resource->homeurl().toHtmlEscaped() + QStringLiteral("\">") +
               escaped_name + QStringLiteral("</a>");
    }
    if (!resource->authors().isEmpty())
    {
        text = tr("%1 by %2").arg(
            text,
            resource->authors().join(QStringLiteral(", ")).toHtmlEscaped());
    }

    setName(text);
    setDescriptionImpl(resource->description(), false);
    setImage(decodeResourcePixmap(resource->imageData(), {64, 64}));
}

QString InfoFrame::renderColorCodes(const QString& input)
{
    // We have to manually set the colors for use.
    //
    // A color is set using §x, with x = a hex number from 0 to f.
    //
    // We traverse the description and, when one of those is found, we create
    // a span element with that color set.
    //
    // TODO: Wrap links inside <a> tags

    QString html(QStringLiteral("<html>"));
    QList<QLatin1String> tags;

    auto it = input.constBegin();
    while (it != input.constEnd())
    {
        // is current char § and is there a following char
        if (*it == u'§' && (it + 1) != input.constEnd())
        {
            const QChar code = *(++it);  // incrementing here!

            const QLatin1StringView color_hex = colorCodeToHex(code);
            const QLatin1String tag_name = formattingCodeToTag(code);

            if (!color_hex.isEmpty())
            {  // color code
                html += QStringLiteral("<span style=\"color: ");
                html += color_hex;
                html += QStringLiteral(";\">");
                tags << QLatin1String("span");
            }
            else if (!tag_name.isEmpty())
            {  // formatting code
                html += u'<';
                html += tag_name;
                html += u'>';
                tags << tag_name;
            }
            else if (code == u'r')
            {  // reset all formatting
                while (!tags.isEmpty())
                {
                    html += QStringLiteral("</");
                    html += tags.takeLast();
                    html += u'>';
                }
            }
            else
            {  // pass unknown codes through
                html += u'§';
                appendHtmlEscapedChar(html, code);
            }
        }
        else
        {
            appendHtmlEscapedChar(html, *it);
        }
        it++;
    }
    while (!tags.isEmpty())
    {
        html += QStringLiteral("</");
        html += tags.takeLast();
        html += u'>';
    }
    html += QStringLiteral("</html>");

    return html;
}

void InfoFrame::clear()
{
    setName();
    setDescription();
    setImage();
}

void InfoFrame::updateHiddenState()
{
    setHidden(ui->descriptionLabel->isHidden() && ui->nameLabel->isHidden());
}

void InfoFrame::setName(const QString& text)
{
    if (text.isEmpty())
    {
        ui->nameLabel->setHidden(true);
    }
    else
    {
        ui->nameLabel->setText(text);
        ui->nameLabel->setHidden(false);
    }
    updateHiddenState();
}

void InfoFrame::setDescription(const QString& text)
{
    setDescriptionImpl(text, false);
}

void InfoFrame::setDescriptionImpl(const QString& text, bool colorcoded)
{
    if (text.isEmpty())
    {
        ui->descriptionLabel->setHidden(true);
        updateHiddenState();
        return;
    }

    ui->descriptionLabel->setHidden(false);
    updateHiddenState();
    ui->descriptionLabel->setToolTip(u""_s);

    const QString collapsed_text = collapseDescription(text);
    bool truncated = false;
    QString prefix;
    if (colorcoded)
    {
        prefix = truncateMinecraftText(collapsed_text, 290, &truncated);
        if (truncated)
        {
            prefix = truncateMinecraftText(collapsed_text, 287, nullptr);
        }
    }
    else
    {
        truncated = collapsed_text.length() > 290;
    }

    if (truncated)
    {
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        m_description = colorcoded ? renderColorCodes(text) : text;
        m_descriptionIsHtml = colorcoded;

        QString label_text;
        if (colorcoded)
        {
            label_text = renderColorCodes(prefix);
            if (label_text.endsWith("</html>"_L1))
            {
                label_text.chop(7);
                label_text +=
                    QStringLiteral("<a href=\"#mod_desc\">...</a></html>");
            }
        }
        else
        {
            QString escaped_prefix = collapsed_text.left(287).toHtmlEscaped();
            escaped_prefix.replace(u'\n', QStringLiteral("<br>"));
            label_text = QStringLiteral("<html><body>") + escaped_prefix +
                         QStringLiteral(
                             "<a href=\"#mod_desc\">...</a></body></html>");
        }
        QObject::connect(ui->descriptionLabel, &QLabel::linkActivated, this,
                         &InfoFrame::descriptionEllipsisHandler,
                         Qt::UniqueConnection);
        ui->descriptionLabel->setText(label_text);
        return;
    }

    QObject::disconnect(ui->descriptionLabel, &QLabel::linkActivated, this,
                        &InfoFrame::descriptionEllipsisHandler);
    ui->descriptionLabel->setOpenExternalLinks(colorcoded);
    ui->descriptionLabel->setTextFormat(colorcoded ? Qt::TextFormat::RichText
                                                   : Qt::TextFormat::PlainText);
    ui->descriptionLabel->setText(
        colorcoded ? renderColorCodes(collapsed_text) : collapsed_text);
}

void InfoFrame::setImage(QPixmap image)
{
    if (image.isNull())
    {
        ui->iconLabel->setHidden(true);
    }
    else
    {
        ui->iconLabel->setHidden(false);
        ui->iconLabel->setPixmap(image);
    }
}

void InfoFrame::descriptionEllipsisHandler(QString /*link*/)
{
    const Qt::TextFormat format =
        m_descriptionIsHtml ? Qt::RichText : Qt::PlainText;
    if (!m_current_box)
    {
        m_current_box = CustomMessageBox::selectable(this, u""_s, m_description);
        m_current_box->setTextFormat(format);
        connect(m_current_box, &QMessageBox::finished, this,
                &InfoFrame::boxClosed);
        m_current_box->show();
    }
    else
    {
        m_current_box->setTextFormat(format);
        m_current_box->setText(m_description);
    }
}

void InfoFrame::boxClosed(int /*result*/)
{
    m_current_box = nullptr;
}

#include "moc_InfoFrame.cpp"
