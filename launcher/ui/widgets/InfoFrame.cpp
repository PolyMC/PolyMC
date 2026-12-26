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

#include <QMessageBox>
#include <QChar>
#include <QLabel>
#include <QList>

#include "InfoFrame.h"
#include "ui_InfoFrame.h"

#include "ui/dialogs/CustomMessageBox.h"

using namespace Qt::StringLiterals;

namespace
{
// https://minecraft.wiki/w/Formatting_codes#Color_codes
QLatin1String colorCodeToHex(QChar code)
{
    switch (code.unicode())
    {
        case '0':
            return QLatin1String("#000000");
        case '1':
            return QLatin1String("#0000AA");
        case '2':
            return QLatin1String("#00AA00");
        case '3':
            return QLatin1String("#00AAAA");
        case '4':
            return QLatin1String("#AA0000");
        case '5':
            return QLatin1String("#AA00AA");
        case '6':
            return QLatin1String("#FFAA00");
        case '7':
            return QLatin1String("#AAAAAA");
        case '8':
            return QLatin1String("#555555");
        case '9':
            return QLatin1String("#5555FF");
        case 'a':
            return QLatin1String("#55FF55");
        case 'b':
            return QLatin1String("#55FFFF");
        case 'c':
            return QLatin1String("#FF5555");
        case 'd':
            return QLatin1String("#FF55FF");
        case 'e':
            return QLatin1String("#FFFF55");
        case 'f':
            return QLatin1String("#FFFFFF");
        default:
            return QLatin1String();
    }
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

InfoFrame::InfoFrame(QWidget* parent) : QFrame(parent), ui(new Ui::InfoFrame)
{
    ui->setupUi(this);
    ui->descriptionLabel->setHidden(true);
    ui->nameLabel->setHidden(true);
    updateHiddenState();
}

InfoFrame::~InfoFrame()
{
    delete ui;
}

void InfoFrame::updateWithMod(const Mod& mod)
{
    if (mod.type() == ResourceType::FOLDER)
    {
        clear();
        return;
    }

    const QString name =
        mod.name().isEmpty() ? mod.internal_id() : mod.name();

    QString text;
    const QString escaped_name = name.toHtmlEscaped();
    if (mod.homeurl().isEmpty())
    {
        text = escaped_name;
    }
    else
    {
        text = QStringLiteral("<a href=\"") + mod.homeurl().toHtmlEscaped() +
               QStringLiteral("\">") + escaped_name + QStringLiteral("</a>");
    }
    if (!mod.authors().isEmpty())
    {
        text += QStringLiteral(" by ") +
                mod.authors().join(QStringLiteral(", ")).toHtmlEscaped();
    }

    setName(text);

    if (mod.description().isEmpty())
    {
        setDescription(QString());
    }
    else
    {
        setDescription(mod.description());
    }

    setImage();
}

void InfoFrame::updateWithResource(const Resource& resource)
{
    setName(resource.name().toHtmlEscaped());
    setImage();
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

            const QLatin1String color_hex = colorCodeToHex(code);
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

void InfoFrame::updateWithResourcePack(ResourcePack& pack)
{
    setName(renderColorCodes(pack.name()));
    setColorCodedDescription(pack.description());
    setImage(pack.image({64, 64}));
}

void InfoFrame::updateWithTexturePack(TexturePack& pack)
{
    setName(renderColorCodes(pack.name()));
    setColorCodedDescription(pack.description());
    setImage(pack.image({64, 64}));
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
    QString label_text;
    if (collapsed_text.length() > 290)
    {
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        m_description = text;
        m_descriptionIsHtml = false;
        QString escaped_prefix = collapsed_text.left(287).toHtmlEscaped();
        escaped_prefix.replace(u'\n', QStringLiteral("<br>"));
        label_text = QStringLiteral("<html><body>") + escaped_prefix +
                     QStringLiteral("<a href=\"#mod_desc\">...</a></body></html>");
        QObject::connect(ui->descriptionLabel, &QLabel::linkActivated, this,
                         &InfoFrame::descriptionEllipsisHandler,
                         Qt::UniqueConnection);
    }
    else
    {
        // Undo what a previous long description set up
        QObject::disconnect(ui->descriptionLabel, &QLabel::linkActivated, this,
                            &InfoFrame::descriptionEllipsisHandler);
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::PlainText);
        label_text = collapsed_text;
    }
    ui->descriptionLabel->setText(label_text);
}

void InfoFrame::setColorCodedDescription(const QString& text)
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
    QString prefix = truncateMinecraftText(collapsed_text, 290, &truncated);
    if (truncated)
    {
        prefix = truncateMinecraftText(collapsed_text, 287, nullptr);
        QString label_text = renderColorCodes(prefix);
        if (label_text.endsWith(QStringLiteral("</html>")))
        {
            label_text.chop(7);
            label_text += QStringLiteral("<a href=\"#mod_desc\">...</a></html>");
        }
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        m_description = renderColorCodes(text);
        m_descriptionIsHtml = true;
        QObject::connect(ui->descriptionLabel, &QLabel::linkActivated, this,
                         &InfoFrame::descriptionEllipsisHandler,
                         Qt::UniqueConnection);
        ui->descriptionLabel->setText(label_text);
    }
    else
    {
        QObject::disconnect(ui->descriptionLabel, &QLabel::linkActivated, this,
                            &InfoFrame::descriptionEllipsisHandler);
        ui->descriptionLabel->setOpenExternalLinks(true);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        ui->descriptionLabel->setText(renderColorCodes(collapsed_text));
    }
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
