#include "OfflineLoginDialog.h"
#include "ui_OfflineLoginDialog.h"

#include "minecraft/auth/AccountTask.h"

#include <QtWidgets/QPushButton>
#include <QDialogButtonBox>
#include <QRegularExpression>
#include <QRegularExpressionMatch>
#include <QString>

#include <climits>

using namespace Qt::StringLiterals;

OfflineLoginDialog::OfflineLoginDialog(QWidget* parent)
    : QDialog(parent), ui(new Ui::OfflineLoginDialog)
{
    ui->setupUi(this);
    ui->progressBar->setVisible(false);
    ui->buttonBox->button(QDialogButtonBox::Ok)->setEnabled(false);
    ui->userTextBox->setFocus();

    connect(ui->buttonBox, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(ui->buttonBox, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(ui->ignoreUsernameGuidelines, &QCheckBox::toggled, this,
            &OfflineLoginDialog::onIgnoreUsernameGuidelinesToggled);

    regex = QRegularExpression(u"^[a-zA-Z0-9_]{2,16}$"_s);
}

OfflineLoginDialog::~OfflineLoginDialog()
{
    if (m_loginTask)
    {
        disconnect(m_loginTask.data(), nullptr, this, nullptr);
        if (m_loginTask->isRunning())
        {
            m_loginTask->abort();
        }
        m_loginTask.clear();
    }
    delete ui;
}

// Stage 1: User interaction
void OfflineLoginDialog::accept()
{
    setUserInputsEnabled(false);
    ui->progressBar->setVisible(true);

    if (m_loginTask)
    {
        disconnect(m_loginTask.data(), nullptr, this, nullptr);
        if (m_loginTask->isRunning())
        {
            m_loginTask->abort();
        }
        m_loginTask.clear();
    }

    // Setup the login task and start it
    m_account = MinecraftAccount::createOffline(ui->userTextBox->text());
    m_loginTask = m_account->loginOffline();
    connect(m_loginTask.data(), &Task::failed, this,
            &OfflineLoginDialog::onTaskFailed);
    connect(m_loginTask.data(), &Task::succeeded, this,
            &OfflineLoginDialog::onTaskSucceeded);
    connect(m_loginTask.data(), &Task::status, this,
            &OfflineLoginDialog::onTaskStatus);
    connect(m_loginTask.data(), &Task::progress, this,
            &OfflineLoginDialog::onTaskProgress);
    m_loginTask->start();
}

void OfflineLoginDialog::setUserInputsEnabled(bool enable)
{
    ui->userTextBox->setEnabled(enable);
    ui->ignoreUsernameGuidelines->setEnabled(enable);
    ui->buttonBox->setEnabled(enable);
}

void OfflineLoginDialog::onIgnoreUsernameGuidelinesToggled(bool checked)
{
    if (checked)
    {
        ui->userTextBox->setMaxLength(INT_MAX);
    }
    else
    {
        ui->userTextBox->setMaxLength(16);
    }

    OfflineLoginDialog::on_userTextBox_textEdited(ui->userTextBox->text());
}

// Enable the OK button only when the textbox contains something.
void OfflineLoginDialog::on_userTextBox_textEdited(const QString& text)
{
    const bool valid_username = ui->ignoreUsernameGuidelines->isChecked() ||
                                regex.matchView(text).hasMatch();

    ui->buttonBox->button(QDialogButtonBox::Ok)
        ->setEnabled(!text.isEmpty() && valid_username);
}

void OfflineLoginDialog::onTaskFailed(const QString& reason)
{
    // Set message
    QString processed;
    for (const QStringView line : QStringView(reason).tokenize(u'\n'))
    {
        if (!line.isEmpty())
        {
            processed += u"<font color='red'>"_s +
                         line.toString().toHtmlEscaped() + u"</font><br />"_s;
        }
        else
        {
            processed += u"<br />"_s;
        }
    }
    ui->label->setText(processed);

    // Re-enable user-interaction
    setUserInputsEnabled(true);
    ui->progressBar->setVisible(false);
}

void OfflineLoginDialog::onTaskSucceeded()
{
    QDialog::accept();
}

void OfflineLoginDialog::onTaskStatus(const QString& status)
{
    ui->label->setText(status);
}

void OfflineLoginDialog::onTaskProgress(qint64 current, qint64 total)
{
    ui->progressBar->setMaximum(total);
    ui->progressBar->setValue(current);
}

// Public interface
MinecraftAccountPtr OfflineLoginDialog::newAccount(QWidget* parent,
                                                   const QString& message)
{
    OfflineLoginDialog dialog(parent);
    dialog.ui->label->setText(message);
    if (dialog.exec() == QDialog::Accepted)
    {
        return dialog.m_account;
    }
    return nullptr;
}

#include "moc_OfflineLoginDialog.cpp"
