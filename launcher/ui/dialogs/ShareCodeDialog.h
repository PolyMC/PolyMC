// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QString>

class ModpackShareManager;
class QLabel;
class QLineEdit;
class QPushButton;

// Shows the code of a new share and copies it as soon as there is one
class ShareCodeDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ShareCodeDialog(QString share_id, QWidget* parent = nullptr);

private:
    void updateCode();
    void copyClicked();
    void copy();

private:
    const QString m_share_id;
    ModpackShareManager* m_shares;
    QLabel* m_status;
    QLineEdit* m_code;
    QPushButton* m_copy;
};
