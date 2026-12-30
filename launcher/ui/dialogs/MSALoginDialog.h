/* Copyright 2013-2021 MultiMC Contributors
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#pragma once

#include <memory>
#include <QtWidgets/QDialog>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>

#include "QObjectPtr.h"
#include "minecraft/auth/MinecraftAccount.h"

namespace Ui
{
class MSALoginDialog;
}

class MSALoginDialog : public QDialog
{
    Q_OBJECT

public:
    explicit MSALoginDialog(QWidget* parent = nullptr);
    ~MSALoginDialog() override;

    MinecraftAccountPtr account() const
    {
        return m_account;
    }

    void open() override;
    void done(int result) override;

protected Q_SLOTS:
    void startLogin();
    void onTaskFailed(const QString& reason);
    void onTaskSucceeded();
    void onTaskStatus(const QString& status);
    void onTaskProgress(qint64 current, qint64 total);
    void showVerificationUriAndCode(const QUrl& uri, const QString& code,
                                    int expiresin);
    void hideVerificationUriAndCode();
    void openUriAndCopyCode();

    void externalLoginTick();

private:
    void stopLoginTask();

    std::unique_ptr<Ui::MSALoginDialog> ui;
    MinecraftAccountPtr m_account;
    QPointer<AccountTask> m_loginTask;
    QTimer m_externalLoginTimer;
    int m_externalLoginElapsed = 0;
    int m_externalLoginTimeout = 0;
    bool m_cancelled = false;
    QUrl m_verification_uri;
    QString m_verification_code;
};
