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

#include "AboutDialog.h"
#include "BuildConfig.h"
#include "ui_AboutDialog.h"
#include <QIcon>
#include "Application.h"

#include <QApplication>
#include <QFile>
#include <QObject>
#include <QPushButton>
#include <QString>
#include <QTextStream>

#include "Markdown.h"

using namespace Qt::StringLiterals;

namespace
{
QString getLink(const QString& link, const QString& name)
{
    return u"&lt;<a href='%1'>%2</a>&gt;"_s.arg(link).arg(name);
}

QString getWebsite(const QString& link)
{
    return getLink(link, QObject::tr("Website"));
}

QString getGitHub(const QString& username)
{
    return getLink(u"https://github.com/"_s + username, u"GitHub"_s);
}

// Credits
// This is a hack, but I can't think of a better way to do this easily without
// screwing with QTextDocument...
QString getCreditsHtml()
{
    QString output;
    QTextStream stream(&output);

    stream << "<center>\n";

    //: %1 is the name of the launcher, determined at build time, e.g. "PolyMC
    //: Developers"
    stream << "<h3>"
           << QObject::tr("%1 Developers", "About Credits")
                  .arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME))
           << "</h3>\n";
    stream << u"<p>LennyMcLennington %1</p>\n"_s
                  .arg(getGitHub(u"LennyMcLennington"_s));
    stream << u"<p>Sefa Eyeoglu (Scrumplex) %1</p>\n"_s
                  .arg(getWebsite(u"https://scrumplex.net"_s));
    stream << u"<p>dada513 %1</p>\n"_s.arg(getGitHub(u"dada513"_s));
    stream << u"<p>txtsd %1</p>\n"_s.arg(getGitHub(u"txtsd"_s));
    stream << u"<p>timoreo %1</p>\n"_s.arg(getGitHub(u"timoreo22"_s));
    stream << u"<p>Ezekiel Smith (ZekeSmith) %1</p>\n"_s
                  .arg(getGitHub(u"ZekeSmith"_s));
    stream
        << u"<p>cozyGalvinism %1</p>\n"_s.arg(getGitHub(u"cozyGalvinism"_s));
    stream << "<br />\n";

    //: %1 is the name of the launcher, determined at build time, e.g. "PolyMC
    //: Contributors"
    stream << "<h3>"
           << QObject::tr("%1 Contributors", "About Credits")
                  .arg(QString::fromUtf8(BuildConfig.LAUNCHER_NAME))
           << "</h3>\n";
    stream << u"<p>DioEgizio %1</p>\n"_s.arg(getGitHub(u"DioEgizio"_s));
    stream << u"<p>flowln %1</p>\n"_s.arg(getGitHub(u"flowln"_s));
    stream
        << u"<p>swirl %1</p>\n"_s.arg(getWebsite(u"https://swurl.xyz/"_s));
    stream << "<br />\n";

    // TODO: possibly retrieve from git history at build time?
    //: %1 is the name of the launcher, determined at build time, e.g. "PolyMC
    //: Developers"
    stream << "<h3>"
           << QObject::tr("%1 Developers", "About Credits").arg(u"MultiMC"_s)
           << "</h3>\n";
    stream << "<p>Andrew Okin &lt;<a "
              "href='mailto:forkk@forkk.net'>forkk@forkk.net</a>&gt;</p>\n";
    stream << u"<p>Petr Mrázek &lt;<a "
        "href='mailto:peterix@gmail.com'>peterix@gmail.com</a>&gt;</p>\n"_s;
    stream
        << "<p>Sky Welch &lt;<a "
           "href='mailto:multimc@bunnies.io'>multimc@bunnies.io</a>&gt;</p>\n";
    stream
        << "<p>Jan (02JanDal) &lt;<a "
           "href='mailto:02jandal@gmail.com'>02jandal@gmail.com</a>&gt;</p>\n";
    stream << "<p>RoboSky &lt;<a "
              "href='https://twitter.com/RoboSky_'>@RoboSky_</a>&gt;</p>\n";
    stream << "<br />\n";

    stream << "<h3>" << QObject::tr("With thanks to", "About Credits")
           << "</h3>\n";
    stream << "<p>Orochimarufan &lt;<a "
              "href='mailto:orochimarufan.x3@gmail.com'>orochimarufan.x3@gmail."
              "com</a>&gt;</p>\n";
    stream << "<p>TakSuyu &lt;<a "
              "href='mailto:taksuyu@gmail.com'>taksuyu@gmail.com</a>&gt;</p>\n";
    stream << "<p>Kilobyte &lt;<a "
              "href='mailto:stiepen22@gmx.de'>stiepen22@gmx.de</a>&gt;</p>\n";
    stream << "<p>Rootbear75 &lt;<a "
              "href='https://twitter.com/rootbear75'>@rootbear75</a>&gt;</p>\n";
    stream << "<p>Zeker Zhayard &lt;<a "
              "href='https://twitter.com/zeker_zhayard'>@Zeker_Zhayard</"
              "a>&gt;</p>\n";
    stream << u"<p>"_s
           << AboutDialog::tr(
                  "Everyone else who <a "
                  "href='https://github.com/PolyMC/PolyMC/graphs/"
                  "contributors'>contributed</a>!")
           << u"</p>\n"_s;
    stream << "<br />\n";

    stream << "</center>\n";
    return output;
}

QString getLicenseHtml()
{
    QFile license_file(u":/documents/COPYING.md"_s);
    if (!license_file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    return Markdown::toHtml(license_file.readAll());
}

}  // namespace

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent), ui(std::make_unique<Ui::AboutDialog>())
{
    ui->setupUi(this);

    const QString launcher_name = QString::fromUtf8(BuildConfig.LAUNCHER_NAME);

    setWindowTitle(tr("About %1").arg(launcher_name));

    const QString credits_html = getCreditsHtml();
    ui->creditsText->setHtml(credits_html);

    const QString license_html = getLicenseHtml();
    ui->licenseText->setHtml(license_html);

    ui->urlLabel->setOpenExternalLinks(true);

    ui->icon->setPixmap(APPLICATION->getThemedIcon(u"logo"_s).pixmap(
        QSize(64, 64), devicePixelRatioF()));
    ui->title->setText(launcher_name);

    ui->versionLabel->setText(QString::fromUtf8(BuildConfig.printableVersionString()));

    const QString architecture_text = QString::fromUtf8(BuildConfig.BUILD_ARCHITECTURE);

    ui->platformLabel->setText(
        BuildConfig.LEGACY_BUILD
            ? tr("Built for %1 %2 (Legacy)")
                  .arg(QString::fromUtf8(BuildConfig.BUILD_PLATFORM), architecture_text)
            : tr("Built for %1 %2")
                  .arg(QString::fromUtf8(BuildConfig.BUILD_PLATFORM), architecture_text));

    if (!BuildConfig.GIT_COMMIT.empty())
    {
        ui->commitLabel->setText(tr("Commit: %1").arg(QString::fromUtf8(BuildConfig.GIT_COMMIT)));
    }
    else
    {
        ui->commitLabel->setVisible(false);
    }

    if (!BuildConfig.BUILD_DATE.empty())
    {
        ui->buildDateLabel->setText(
            tr("Build date: %1").arg(QString::fromUtf8(BuildConfig.BUILD_DATE)));
    }
    else
    {
        ui->buildDateLabel->setVisible(false);
    }

    if (!BuildConfig.VERSION_CHANNEL.empty())
    {
        ui->channelLabel->setText(
            tr("Channel: %1").arg(QString::fromUtf8(BuildConfig.VERSION_CHANNEL)));
    }
    else
    {
        ui->channelLabel->setVisible(false);
    }

    const QString url_text(
        u"<html><head/><body><p><a href=\"%1\">%1</a></p></body></html>"_s);
    ui->urlLabel->setText(url_text.arg(QString::fromUtf8(BuildConfig.LAUNCHER_GIT)));

    const QString copyright_text(u"© 2021-2026 %1"_s);
    ui->copyLabel->setText(copyright_text.arg(QString::fromUtf8(BuildConfig.LAUNCHER_COPYRIGHT)));

    connect(ui->closeButton, &QPushButton::clicked, this, &AboutDialog::close);

    connect(ui->aboutQt, &QPushButton::clicked, qApp, &QApplication::aboutQt);
}

AboutDialog::~AboutDialog() = default;

#include "moc_AboutDialog.cpp"
