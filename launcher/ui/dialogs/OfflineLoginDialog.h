#pragma once

#include <QtWidgets/QDialog>
#include <QPointer>
#include <QRegularExpression>
#include <QString>

#include "minecraft/auth/MinecraftAccount.h"
#include "tasks/Task.h"

namespace Ui
{
class OfflineLoginDialog;
}

class OfflineLoginDialog : public QDialog
{
    Q_OBJECT

public:
    ~OfflineLoginDialog();

    static MinecraftAccountPtr newAccount(QWidget* parent,
                                          const QString& message);

private:
    explicit OfflineLoginDialog(QWidget* parent = nullptr);

    void setUserInputsEnabled(bool enable);

protected Q_SLOTS:
    void accept();

    void onTaskFailed(const QString& reason);
    void onTaskSucceeded();
    void onTaskStatus(const QString& status);
    void onTaskProgress(qint64 current, qint64 total);

    void on_userTextBox_textEdited(const QString& text);
    void onIgnoreUsernameGuidelinesToggled(bool checked);

private:
    Ui::OfflineLoginDialog* ui;
    MinecraftAccountPtr m_account;
    QPointer<Task> m_loginTask;
    QRegularExpression regex;
};
