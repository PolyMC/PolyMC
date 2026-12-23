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

#include "UpdateDialog.h"
#include "ui_UpdateDialog.h"
#include <QDebug>
#include <QJsonObject>
#include <QObject>
#include <QRegularExpression>
#include <QUrl>
#include <utility>
#include "Application.h"
#include <settings/SettingsObject.h>
#include <Json.h>
#include "net/Download.h"

#include "BuildConfig.h"
#include "Markdown.h"

namespace
{
class ChangelogBufferGuard : public QObject
{
public:
    ChangelogBufferGuard(std::shared_ptr<QByteArray> buffer, QObject* parent)
        : QObject(parent), m_buffer(std::move(buffer))
    {
    }

private:
    std::shared_ptr<QByteArray> m_buffer;
};
}  // namespace

UpdateDialog::UpdateDialog(bool hasUpdate, QWidget* parent)
    : QDialog(parent), ui(new Ui::UpdateDialog)
{
    ui->setupUi(this);
    auto channel = APPLICATION->settings()->get("UpdateChannel").toString();
    if (hasUpdate)
    {
        ui->label->setText(tr("A new %1 update is available!").arg(channel));
    }
    else
    {
        ui->label->setText(
            tr("No %1 updates found. You are running the latest version.")
                .arg(channel));
        ui->btnUpdateNow->setHidden(true);
        ui->btnUpdateLater->setText(tr("Close"));
    }
    ui->changelogBrowser->setHtml(
        tr("<center><h1>Loading changelog...</h1></center>"));
    loadChangelog();
    restoreGeometry(QByteArray::fromBase64(
        APPLICATION->settings()->get("UpdateDialogGeometry").toByteArray()));
}

UpdateDialog::~UpdateDialog()
{
    if (dljob)
    {
        disconnect(dljob.get(), nullptr, this, nullptr);
        if (dljob->isRunning())
        {
            dljob->abort();
        }
    }
    delete ui;
}

void UpdateDialog::loadChangelog()
{
    if (dljob)
    {
        disconnect(dljob.get(), nullptr, this, nullptr);
        if (dljob->isRunning())
        {
            dljob->abort();
        }
    }
    auto channel = APPLICATION->settings()->get("UpdateChannel").toString();
    dljob = new NetJob("Changelog", APPLICATION->network());
    changelogData = std::make_shared<QByteArray>();
    QString url;
    if (channel == "stable")
    {
        url = QString(
                  "https://raw.githubusercontent.com/PolyMC/PolyMC/%1/"
                  "changelog.md")
                  .arg(channel);
        m_changelogType = CHANGELOG_MARKDOWN;
    }
    else
    {
        url = QString(
                  "https://api.github.com/repos/PolyMC/PolyMC/compare/%1...%2")
                  .arg(BuildConfig.GIT_COMMIT, channel);
        m_changelogType = CHANGELOG_COMMITS;
    }
    auto download =
        Net::Download::makeByteArray(QUrl(url), changelogData.get());
    // Keep the buffer alive until the Download (and its ByteArraySink) is
    // destroyed, since NetJob/Download are freed via deleteLater().
    new ChangelogBufferGuard(changelogData, download.get());
    dljob->addNetAction(download);
    connect(dljob.get(), &NetJob::succeeded, this,
            &UpdateDialog::changelogLoaded);
    connect(dljob.get(), &NetJob::failed, this, &UpdateDialog::changelogFailed);
    dljob->start();
}

QString reprocessMarkdown(QByteArray markdown)
{
    static const QRegularExpression issueRegex("GH-([0-9]+)");
    QString output = Markdown::toHtml(markdown);

    output.replace(
        issueRegex,
        "<a href=\"https://github.com/PolyMC/PolyMC/issues/\\1\">GH-\\1</a>");
    return output;
}

namespace
{
void printCommits(QString& result, const QJsonObject& root)
{
    static const QRegularExpression regexp(
        "(?<prefix>(GH-(?<issuenr>[0-9]+))|(NOISSUE)|(SCRATCH))? "
        "*(?<rest>.*) *");
    result +=
        "<table cellspacing=0 cellpadding=2 style='border-width: 1px; "
        "border-style: solid'>";
    auto commitarray = Json::requireArray(root, "commits");
    for (int i = commitarray.size() - 1; i >= 0; i--)
    {
        const auto& commitval = commitarray[i];
        auto commitobj = Json::requireObject(commitval);
        auto parents_info = Json::ensureArray(commitobj, "parents");
        // NOTE: this ignores merge commits, because they have more than
        // one parent
        if (parents_info.size() > 1)
        {
            continue;
        }
        auto commit_url = Json::requireString(commitobj, "html_url");
        auto commit_info = Json::requireObject(commitobj, "commit");
        auto commit_message = Json::requireString(commit_info, "message");
        auto lines = commit_message.split('\n');
        auto match =
            regexp.match(lines.takeFirst(), 0, QRegularExpression::NormalMatch);
        auto issuenr = match.captured("issuenr");
        auto prefix = match.captured("prefix");
        auto rest = match.captured("rest");
        result += "<tr><td>";
        if (issuenr.length())
        {
            result += QString(
                          "<a "
                          "href=\"https://github.com/PolyMC/PolyMC/"
                          "issues/%1\">GH-%2</a>")
                          .arg(issuenr, issuenr);
        }
        else if (prefix.length())
        {
            result += QString("<a href=\"%1\">%2</a>")
                          .arg(commit_url.toHtmlEscaped(),
                               prefix.toHtmlEscaped());
        }
        else
        {
            result += QString("<a href=\"%1\">NOISSUE</a>")
                          .arg(commit_url.toHtmlEscaped());
        }
        result += "</td>";
        lines.prepend(rest);
        for (auto& line : lines)
        {
            line = line.toHtmlEscaped();
        }
        result += "<td><p>" + lines.join("<br />") + "</p></td></tr>";
    }
    result += "</table>";
}
}  // namespace

QString reprocessCommits(QByteArray json)
{
    auto channel = APPLICATION->settings()->get("UpdateChannel").toString();
    try
    {
        QString result;
        auto document = Json::requireDocument(json);
        auto rootobject = Json::requireObject(document);
        auto status = Json::requireString(rootobject, "status");
        auto diff_url = Json::requireString(rootobject, "html_url");

        if (status == "identical")
        {
            return QObject::tr(
                       "<p>There are no code changes between your current "
                       "version and latest %1.</p>")
                .arg(channel.toHtmlEscaped());
        }
        else if (status == "ahead")
        {
            result += QObject::tr(
                "<p>Following commits were added since last update:</p>");
            printCommits(result, rootobject);
        }
        else if (status == "diverged")
        {
            auto commit_ahead = Json::requireInteger(rootobject, "ahead_by");
            auto commit_behind = Json::requireInteger(rootobject, "behind_by");
            result += QObject::tr(
                          "<p>The update removes %1 commits and adds the "
                          "following %2:</p>")
                          .arg(commit_behind)
                          .arg(commit_ahead);
            printCommits(result, rootobject);
        }
        result += QObject::tr(
                      "<p>You can <a href=\"%1\">look at the changes on "
                      "github</a>.</p>")
                      .arg(diff_url.toHtmlEscaped());
        return result;
    }
    catch (const JSONValidationError& e)
    {
        qWarning() << "Got an unparseable commit log from github:" << e.what();
        qDebug() << json;
    }
    return QString();
}

void UpdateDialog::changelogLoaded()
{
    if (!changelogData)
    {
        return;
    }
    QString result;
    switch (m_changelogType)
    {
        case CHANGELOG_COMMITS:
            result = reprocessCommits(*changelogData);
            break;
        case CHANGELOG_MARKDOWN:
            result = reprocessMarkdown(*changelogData);
            break;
    }
    changelogData->clear();
    ui->changelogBrowser->setHtml(result);
}

void UpdateDialog::changelogFailed(QString reason)
{
    ui->changelogBrowser->setHtml(
        tr("<p align=\"center\"><span style=\"font-size:22pt;\">Failed to "
           "fetch changelog... Error: %1</span></p>")
            .arg(reason.toHtmlEscaped()));
}

void UpdateDialog::on_btnUpdateLater_clicked()
{
    reject();
}

void UpdateDialog::on_btnUpdateNow_clicked()
{
    done(UPDATE_NOW);
}

void UpdateDialog::done(int r)
{
    APPLICATION->settings()->set("UpdateDialogGeometry",
                                 saveGeometry().toBase64());
    QDialog::done(r);
}

#include "moc_UpdateDialog.cpp"
