// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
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
 */

#include "ScrollMessageBox.h"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QTextBrowser>
#include <QVBoxLayout>

ScrollMessageBox::ScrollMessageBox(QWidget* parent, const QString& title,
                                   const QString& text, const QString& body,
                                   const QList<QUrl>& urls)
    : QDialog(parent), m_urls(urls)
{
    setWindowTitle(title);
    resize(500, 455);

    auto* layout = new QVBoxLayout(this);

    auto* label = new QLabel(text, this);
    label->setTextFormat(Qt::RichText);
    label->setWordWrap(true);
    layout->addWidget(label);

    auto* browser = new QTextBrowser(this);
    browser->setAccessibleName(tr("Message details"));
    browser->setAcceptRichText(true);
    browser->setOpenExternalLinks(true);
    browser->setText(body);
    layout->addWidget(browser);

    auto* buttons = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, Qt::Horizontal, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    if (!m_urls.isEmpty())
    {
        auto* open_all_btn =
            buttons->addButton(tr("Open All"), QDialogButtonBox::ActionRole);
        connect(open_all_btn, &QPushButton::clicked, this,
                &ScrollMessageBox::openAll);
    }
    layout->addWidget(buttons);

    setTabOrder(browser, buttons);
}

void ScrollMessageBox::openAll()
{
    for (const QUrl& url : m_urls)
    {
        QDesktopServices::openUrl(url);
    }
}

#include "moc_ScrollMessageBox.cpp"
