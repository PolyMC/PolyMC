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

#include "ProfileSetupDialog.h"
#include "Logging.h"
#include "ui_ProfileSetupDialog.h"

#include <QPushButton>
#include <QAction>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QJsonDocument>
#include <QDebug>

#include <Application.h>
#include "minecraft/auth/AuthRequest.h"
#include "minecraft/auth/Parsers.h"

using namespace Qt::StringLiterals;

ProfileSetupDialog::ProfileSetupDialog(MinecraftAccountPtr account,
                                       QWidget* parent)
    : QDialog(parent),
      m_accountToSetup(account),
      ui(std::make_unique<Ui::ProfileSetupDialog>())
{
    ui->setupUi(this);
    connect(ui->buttonBox, &QDialogButtonBox::accepted, this,
            &ProfileSetupDialog::onButtonBoxAccepted);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    ui->errorLabel->setTextFormat(Qt::PlainText);
    ui->errorLabel->setVisible(false);

    goodIcon = APPLICATION->getThemedIcon(u"status-good"_s);
    yellowIcon = APPLICATION->getThemedIcon(u"status-yellow"_s);
    badIcon = APPLICATION->getThemedIcon(u"status-bad"_s);

    const QRegularExpression permitted_names(u"[a-zA-Z0-9_]{3,16}"_s);
    auto* name_edit = ui->nameEdit;
    name_edit->setValidator(
        new QRegularExpressionValidator(permitted_names, name_edit));
    name_edit->setClearButtonEnabled(true);
    validityAction =
        name_edit->addAction(yellowIcon, QLineEdit::LeadingPosition);
    connect(name_edit, &QLineEdit::textEdited, this,
            &ProfileSetupDialog::nameEdited);

    checkStartTimer.setSingleShot(true);
    connect(&checkStartTimer, &QTimer::timeout, this,
            &ProfileSetupDialog::startCheck);

    setNameStatus(NameStatus::NotSet, QString());
}

ProfileSetupDialog::~ProfileSetupDialog() = default;

void ProfileSetupDialog::onButtonBoxAccepted()
{
    setupProfile(currentCheck);
}

void ProfileSetupDialog::setNameStatus(ProfileSetupDialog::NameStatus status,
                                       const QString& error)
{
    nameStatus = status;
    auto* ok_button = ui->buttonBox->button(QDialogButtonBox::Ok);
    switch (nameStatus)
    {
        case NameStatus::Available:
            validityAction->setIcon(goodIcon);
            ok_button->setEnabled(true);
            break;
        case NameStatus::NotSet:
        case NameStatus::Pending:
            validityAction->setIcon(yellowIcon);
            ok_button->setEnabled(false);
            break;
        case NameStatus::Exists:
        case NameStatus::Error:
            validityAction->setIcon(badIcon);
            ok_button->setEnabled(false);
            break;
    }
    if (!error.isEmpty())
    {
        ui->errorLabel->setText(error);
        ui->errorLabel->setVisible(true);
    }
    else
    {
        ui->errorLabel->setVisible(false);
    }
}

void ProfileSetupDialog::nameEdited(const QString& name)
{
    if (!ui->nameEdit->hasAcceptableInput())
    {
        checkStartTimer.stop();
        queuedCheck.clear();
        setNameStatus(NameStatus::NotSet,
                      tr("Name is too short - must be between 3 and 16 "
                         "characters long."));
        return;
    }
    scheduleCheck(name);
}

void ProfileSetupDialog::scheduleCheck(const QString& name)
{
    queuedCheck = name;
    setNameStatus(NameStatus::Pending);
    checkStartTimer.start(1000);
}

void ProfileSetupDialog::startCheck()
{
    if (isChecking || isWorking)
    {
        return;
    }
    if (queuedCheck.isEmpty())
    {
        return;
    }
    checkName(queuedCheck);
}

void ProfileSetupDialog::checkName(const QString& name)
{
    if (isChecking)
    {
        return;
    }

    checkStartTimer.stop();
    currentCheck = name;
    queuedCheck.clear();
    isChecking = true;

    const auto token = m_accountToSetup->accessToken();

    const QString url =
        u"https://api.minecraftservices.com/minecraft/profile/name/"
        "%1/available"_s
            .arg(currentCheck);
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Authorization",
                         u"Bearer %1"_s.arg(token).toUtf8());

    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &ProfileSetupDialog::checkFinished);
    requestor->get(request);
}

void ProfileSetupDialog::checkFinished(
    QNetworkReply::NetworkError error, QByteArray payload,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    if (requestor)
    {
        requestor->deleteLater();
    }

    if (isWorking)
    {
        isChecking = false;
        return;
    }

    // The name was changed while it was being checked, so this result is
    // outdated. Don't show it (OK would create the old name), check the current
    // name instead once the debounce timer has elapsed.
    if (currentCheck != ui->nameEdit->text())
    {
        isChecking = false;
        if (ui->nameEdit->hasAcceptableInput() && !checkStartTimer.isActive())
        {
            startCheck();
        }
        return;
    }

    checkStartTimer.stop();
    queuedCheck.clear();

    if (error == QNetworkReply::NoError)
    {
        const auto doc = QJsonDocument::fromJson(payload);
        const auto root = doc.object();
        const auto status_value = root.value("status"_L1).toString(u"INVALID"_s);
        if (status_value == "AVAILABLE"_L1)
        {
            setNameStatus(NameStatus::Available);
        }
        else if (status_value == "DUPLICATE"_L1)
        {
            setNameStatus(NameStatus::Exists,
                          tr("Minecraft profile with name %1 already exists.")
                              .arg(currentCheck));
        }
        else if (status_value == "NOT_ALLOWED"_L1)
        {
            setNameStatus(NameStatus::Exists,
                          tr("The name %1 is not allowed.").arg(currentCheck));
        }
        else
        {
            setNameStatus(
                NameStatus::Error,
                tr("Unhandled profile name status: %1").arg(status_value));
        }
    }
    else
    {
        setNameStatus(NameStatus::Error,
                      tr("Failed to check name availability."));
    }
    isChecking = false;
}

void ProfileSetupDialog::setupProfile(const QString& name)
{
    if (isWorking)
    {
        return;
    }

    checkStartTimer.stop();
    queuedCheck.clear();

    const auto token = m_accountToSetup->accessToken();

    const QString url = u"https://api.minecraftservices.com/minecraft/profile"_s;
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_s);
    request.setRawHeader("Accept", "application/json");
    request.setRawHeader("Authorization",
                         u"Bearer %1"_s.arg(token).toUtf8());

    const QJsonObject payload_object{{u"profileName"_s, name}};
    const auto payload =
        QJsonDocument(payload_object).toJson(QJsonDocument::Compact);

    AuthRequest* requestor = new AuthRequest(this);
    connect(requestor, &AuthRequest::finished, this,
            &ProfileSetupDialog::setupProfileFinished);
    requestor->post(request, payload);
    isWorking = true;

    ui->nameEdit->setEnabled(false);
    ui->buttonBox->button(QDialogButtonBox::Ok)->setEnabled(false);
    ui->buttonBox->button(QDialogButtonBox::Cancel)->setEnabled(false);
}

namespace
{

struct MojangError
{
    static MojangError fromJSON(const QByteArray& data)
    {
        MojangError out;
        out.rawError = QString::fromUtf8(data);
        const auto doc = QJsonDocument::fromJson(data);
        const auto object = doc.object();

        out.fullyParsed = true;
        out.fullyParsed &= Parsers::getString(object.value("path"_L1), out.path);
        out.fullyParsed &=
            Parsers::getString(object.value("error"_L1), out.error);
        out.fullyParsed &= Parsers::getString(object.value("errorMessage"_L1),
                                              out.errorMessage);

        return out;
    }

    QString rawError;
    bool fullyParsed = false;

    QString path;
    QString error;
    QString errorMessage;
};

}  // namespace

void ProfileSetupDialog::setupProfileFinished(
    QNetworkReply::NetworkError error, QByteArray payload,
    QList<QNetworkReply::RawHeaderPair> /*headers*/
)
{
    auto requestor = qobject_cast<AuthRequest*>(QObject::sender());
    if (requestor)
    {
        requestor->deleteLater();
    }

    isWorking = false;
    if (error == QNetworkReply::NoError)
    {
        /*
         * data contains the profile in the response
         * ... we could parse it and update the account, but let's just return
         * back to the normal login flow instead...
         */
        accept();
    }
    else
    {
        const auto parsed_error = MojangError::fromJSON(payload);
        QString error_detail;
        if (!parsed_error.errorMessage.isEmpty())
        {
            error_detail = parsed_error.errorMessage;
        }
        else if (!parsed_error.rawError.trimmed().isEmpty())
        {
            error_detail = parsed_error.rawError.trimmed();
        }
        else if (requestor && !requestor->errorString_.isEmpty())
        {
            error_detail = requestor->errorString_;
        }
        else
        {
            error_detail =
                tr("Unknown error (%1)").arg(static_cast<int>(error));
        }
        ui->errorLabel->setVisible(true);
        ui->errorLabel->setText(tr("The server returned the following error:") +
                                u"\n\n"_s + error_detail);
        qCDebug(lcLauncher) << parsed_error.rawError;
        ui->nameEdit->setEnabled(true);
        ui->buttonBox->button(QDialogButtonBox::Cancel)->setEnabled(true);
        ui->buttonBox->button(QDialogButtonBox::Ok)
            ->setEnabled(nameStatus == NameStatus::Available);
    }
}

#include "moc_ProfileSetupDialog.cpp"
