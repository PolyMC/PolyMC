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
    QString intermediatetext = text.trimmed();
    bool prev = false;
    QChar rem(u'\n');
    QString finaltext;
    finaltext.reserve(intermediatetext.size());
    for (const QChar& c : intermediatetext)
    {
        if (c == rem && prev)
        {
            continue;
        }
        prev = (c == rem);
        finaltext += c;
    }
    return finaltext;
}

QString truncateMinecraftText(const QString& input, int maxVisibleChars,
                              bool* truncated)
{
    QString out;
    out.reserve(qMin(input.size(), maxVisibleChars + 32));
    int visible = 0;
    for (int i = 0; i < input.size(); ++i)
    {
        if (input[i] == u'§' && i + 1 < input.size())
        {
            out += input[i];
            out += input[i + 1];
            ++i;
            continue;
        }
        if (visible >= maxVisibleChars)
        {
            if (truncated)
            {
                *truncated = true;
            }
            return out;
        }
        out += input[i];
        ++visible;
    }
    if (truncated)
    {
        *truncated = false;
    }
    return out;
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

void InfoFrame::updateWithMod(Mod const& m)
{
    if (m.type() == ResourceType::FOLDER)
    {
        clear();
        return;
    }

    QString text = u""_s;
    QString name = u""_s;
    if (m.name().isEmpty())
    {
        name = m.internal_id();
    }
    else
    {
        name = m.name();
    }

    const QString escapedName = name.toHtmlEscaped();
    if (m.homeurl().isEmpty())
    {
        text = escapedName;
    }
    else
    {
        text = QStringLiteral("<a href=\"") + m.homeurl().toHtmlEscaped() +
               QStringLiteral("\">") + escapedName + QStringLiteral("</a>");
    }
    if (!m.authors().isEmpty())
    {
        text += QStringLiteral(" by ") +
                m.authors().join(QStringLiteral(", ")).toHtmlEscaped();
    }

    setName(text);

    if (m.description().isEmpty())
    {
        setDescription(QString());
    }
    else
    {
        setDescription(m.description());
    }

    setImage();
}

void InfoFrame::updateWithResource(const Resource& resource)
{
    setName(resource.name().toHtmlEscaped());
    setImage();
}

QString InfoFrame::renderColorCodes(QString input)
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
            auto const& code = *(++it);  // incrementing here!

            const QLatin1String colorHex = colorCodeToHex(code);
            const QLatin1String tagName = formattingCodeToTag(code);

            if (!colorHex.isEmpty())
            {  // color code
                html += QStringLiteral("<span style=\"color: ");
                html += colorHex;
                html += QStringLiteral(";\">");
                tags << QLatin1String("span");
            }
            else if (!tagName.isEmpty())
            {  // formatting code
                html += u'<';
                html += tagName;
                html += u'>';
                tags << tagName;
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

void InfoFrame::updateWithResourcePack(ResourcePack& resource_pack)
{
    setName(renderColorCodes(resource_pack.name()));
    setColorCodedDescription(resource_pack.description());
    setImage(resource_pack.image({64, 64}));
}

void InfoFrame::updateWithTexturePack(TexturePack& texture_pack)
{
    setName(renderColorCodes(texture_pack.name()));
    setColorCodedDescription(texture_pack.description());
    setImage(texture_pack.image({64, 64}));
}

void InfoFrame::clear()
{
    setName();
    setDescription();
    setImage();
}

void InfoFrame::updateHiddenState()
{
    if (ui->descriptionLabel->isHidden() && ui->nameLabel->isHidden())
    {
        setHidden(true);
    }
    else
    {
        setHidden(false);
    }
}

void InfoFrame::setName(QString text)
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

void InfoFrame::setDescription(QString text)
{
    if (text.isEmpty())
    {
        ui->descriptionLabel->setHidden(true);
        updateHiddenState();
        return;
    }
    else
    {
        ui->descriptionLabel->setHidden(false);
        updateHiddenState();
    }
    ui->descriptionLabel->setToolTip(u""_s);
    const QString finaltext = collapseDescription(text);
    QString labeltext;
    if (finaltext.length() > 290)
    {
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        m_description = text;
        m_descriptionIsHtml = false;
        QString escapedPrefix = finaltext.left(287).toHtmlEscaped();
        escapedPrefix.replace(u'\n', QStringLiteral("<br>"));
        labeltext = QStringLiteral("<html><body>") + escapedPrefix +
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
        labeltext = finaltext;
    }
    ui->descriptionLabel->setText(labeltext);
}

void InfoFrame::setColorCodedDescription(QString text)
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

    const QString finaltext = collapseDescription(text);
    bool truncated = false;
    QString prefix = truncateMinecraftText(finaltext, 290, &truncated);
    if (truncated)
    {
        prefix = truncateMinecraftText(finaltext, 287, nullptr);
        QString labeltext = renderColorCodes(prefix);
        if (labeltext.endsWith(QStringLiteral("</html>")))
        {
            labeltext.chop(7);
            labeltext += QStringLiteral("<a href=\"#mod_desc\">...</a></html>");
        }
        ui->descriptionLabel->setOpenExternalLinks(false);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        m_description = renderColorCodes(text);
        m_descriptionIsHtml = true;
        QObject::connect(ui->descriptionLabel, &QLabel::linkActivated, this,
                         &InfoFrame::descriptionEllipsisHandler,
                         Qt::UniqueConnection);
        ui->descriptionLabel->setText(labeltext);
    }
    else
    {
        QObject::disconnect(ui->descriptionLabel, &QLabel::linkActivated, this,
                            &InfoFrame::descriptionEllipsisHandler);
        ui->descriptionLabel->setOpenExternalLinks(true);
        ui->descriptionLabel->setTextFormat(Qt::TextFormat::RichText);
        ui->descriptionLabel->setText(renderColorCodes(finaltext));
    }
}

void InfoFrame::setImage(QPixmap img)
{
    if (img.isNull())
    {
        ui->iconLabel->setHidden(true);
    }
    else
    {
        ui->iconLabel->setHidden(false);
        ui->iconLabel->setPixmap(img);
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
