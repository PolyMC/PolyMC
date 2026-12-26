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

#include "MSALoginDialog.h"
#include "ui_MSALoginDialog.h"

#include "DesktopServices.h"
#include "QRCode.h"
#include "minecraft/auth/AccountTask.h"

#include <QtWidgets/QPushButton>
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QLayout>
#include <QMetaObject>
#include <QObject>
#include <QPixmap>
#include <QUrl>
#include <QUrlQuery>

#include <math.h>

#include <algorithm>

using namespace Qt::StringLiterals;

namespace
{

QUrl buildVerificationUrl(const QUrl& uri, const QString& code)
{
    QUrl result = uri;
    const QString host = result.host();
    if (!code.isEmpty() &&
        (host.compare(QStringLiteral("www.microsoft.com"),
                      Qt::CaseInsensitive) == 0 ||
         host.compare(QStringLiteral("microsoft.com"), Qt::CaseInsensitive) ==
             0) &&
        result.path() == QStringLiteral("/link"))
    {
        QUrlQuery query(result);
        if (!query.hasQueryItem(QStringLiteral("otc")))
        {
            query.addQueryItem(QStringLiteral("otc"), code);
            result.setQuery(query);
        }
    }
    return result;
}

}  // namespace

MSALoginDialog::MSALoginDialog(QWidget* parent)
    : QDialog(parent), ui(new Ui::MSALoginDialog)
{
    ui->setupUi(this);
    ui->verticalLayout->setSizeConstraint(QLayout::SetFixedSize);
    ui->qrCodeLabel->setVisible(false);
    ui->progressBar->setVisible(false);
    ui->actionButton->setVisible(false);

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui->actionButton, &QPushButton::clicked, this,
            &MSALoginDialog::openUriAndCopyCode);
    connect(&m_externalLoginTimer, &QTimer::timeout, this,
            &MSALoginDialog::externalLoginTick);
}

void MSALoginDialog::open()
{
    m_cancelled = false;
    if (!m_loginTask)
    {
        ui->progressBar->setVisible(true);
        ui->label->setText(tr("Sending request to auth servers..."));
        QMetaObject::invokeMethod(this, &MSALoginDialog::startLogin,
                                  Qt::QueuedConnection);
    }

    QDialog::open();
}

void MSALoginDialog::startLogin()
{
    if (m_cancelled || m_loginTask)
    {
        return;
    }

    // Setup the login task and start it
    m_account = MinecraftAccount::createBlankMSA();
    m_loginTask = m_account->loginMSA();
    connect(m_loginTask.data(), &Task::failed, this,
            &MSALoginDialog::onTaskFailed);
    connect(m_loginTask.data(), &Task::succeeded, this,
            &MSALoginDialog::onTaskSucceeded);
    connect(m_loginTask.data(), &Task::status, this,
            &MSALoginDialog::onTaskStatus);
    connect(m_loginTask.data(), &Task::progress, this,
            &MSALoginDialog::onTaskProgress);
    connect(m_loginTask.data(), &AccountTask::showVerificationUriAndCode, this,
            &MSALoginDialog::showVerificationUriAndCode);
    connect(m_loginTask.data(), &AccountTask::hideVerificationUriAndCode, this,
            &MSALoginDialog::hideVerificationUriAndCode);
    m_loginTask->start();
}

void MSALoginDialog::done(int result)
{
    stopLoginTask();
    QDialog::done(result);
}

void MSALoginDialog::stopLoginTask()
{
    m_cancelled = true;
    m_externalLoginTimer.stop();
    if (m_loginTask)
    {
        disconnect(m_loginTask.data(), nullptr, this, nullptr);
        if (m_loginTask->isRunning())
        {
            m_loginTask->abort();
        }
        m_loginTask.clear();
    }
}

MSALoginDialog::~MSALoginDialog()
{
    stopLoginTask();
    delete ui;
}

void MSALoginDialog::externalLoginTick()
{
    m_externalLoginElapsed++;
    ui->progressBar->setValue(m_externalLoginElapsed);

    if (m_externalLoginElapsed >= m_externalLoginTimeout)
    {
        m_externalLoginTimer.stop();
    }
}

void MSALoginDialog::openUriAndCopyCode()
{
    DesktopServices::openUrl(m_verification_uri);
    QClipboard* cb = QApplication::clipboard();
    cb->setText(m_verification_code);
}

void MSALoginDialog::showVerificationUriAndCode(const QUrl& uri,
                                                const QString& code,
                                                int expiresin)
{
    m_externalLoginElapsed = 0;
    m_externalLoginTimeout = expiresin;

    m_externalLoginTimer.setInterval(1000);
    m_externalLoginTimer.setSingleShot(false);
    m_externalLoginTimer.start();

    ui->progressBar->setMaximum(expiresin);
    ui->progressBar->setValue(m_externalLoginElapsed);

    const QUrl login_url = buildVerificationUrl(uri, code);
    const QString href = login_url.toString().toHtmlEscaped();
    const QString display_url = uri.toString().toHtmlEscaped();
    const QString link_string =
        u"<a href=\"%1\">%2</a>"_s.arg(href, display_url);
    ui->label->setText(
        tr("<p>Please open %1 in a browser and enter the code <b>%2</b>, or "
           "scan the QR code below, to proceed with login.</p>")
            .arg(link_string, code.toHtmlEscaped()));

    const QRCode qr = QRCode::encodeText(login_url.toString());
    if (qr.isValid())
    {
        constexpr int k_border = 4;
        constexpr int k_target_logical_px = 192;
        const qreal dpr = devicePixelRatioF();
        const int total_modules = qr.size() + k_border * 2;
        const int scale =
            std::max(1, static_cast<int>(
                            lround(k_target_logical_px * dpr / total_modules)));
        QPixmap pixmap = QPixmap::fromImage(qr.toImage(scale, k_border));
        pixmap.setDevicePixelRatio(dpr);
        ui->qrCodeLabel->setPixmap(pixmap);
        ui->qrCodeLabel->setToolTip(login_url.toString());
        ui->qrCodeLabel->setVisible(true);
    }
    else
    {
        ui->qrCodeLabel->clear();
        ui->qrCodeLabel->setVisible(false);
    }

    m_verification_uri = login_url;
    m_verification_code = code;
    ui->actionButton->setVisible(true);
}

void MSALoginDialog::hideVerificationUriAndCode()
{
    m_externalLoginTimer.stop();
    ui->qrCodeLabel->clear();
    ui->qrCodeLabel->setVisible(false);
    ui->actionButton->setVisible(false);
}

void MSALoginDialog::onTaskFailed(const QString& reason)
{
    // Set message
    auto lines = reason.split(u'\n');
    QString processed;
    for (const auto& line : std::as_const(lines))
    {
        if (line.size())
        {
            processed +=
                u"<font color='red'>"_s + line.toHtmlEscaped() + u"</font><br />"_s;
        }
        else
        {
            processed += u"<br />"_s;
        }
    }
    ui->label->setText(processed);

    ui->qrCodeLabel->clear();
    ui->qrCodeLabel->setVisible(false);
    ui->progressBar->setVisible(false);
    ui->actionButton->setVisible(false);
}

void MSALoginDialog::onTaskSucceeded()
{
    QDialog::accept();
}

void MSALoginDialog::onTaskStatus(const QString& status)
{
    ui->label->setText(status);
}

void MSALoginDialog::onTaskProgress(qint64 current, qint64 total)
{
    ui->progressBar->setMaximum(total);
    ui->progressBar->setValue(current);
}

#include "moc_MSALoginDialog.cpp"
