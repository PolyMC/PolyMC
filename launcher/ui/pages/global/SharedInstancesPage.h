// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QWidget>

#include <QIcon>

#include "ui/pages/BasePage.h"

class ModpackShareManager;
class QLabel;
class QLineEdit;
class QPushButton;
class QTreeWidget;

// Lists the modpacks that are being shared, with their share codes
class SharedInstancesPage : public QWidget, public BasePage
{
    Q_OBJECT

public:
    explicit SharedInstancesPage(QWidget* parent = nullptr);

    QString displayName() const override
    {
        return tr("Shared Instances");
    }
    QIcon icon() const override;
    QString id() const override
    {
        return QStringLiteral("shared-instances");
    }
    void retranslate() override;

private:
    QString selectedId() const;
    void updateList();
    void updateSelection();
    void copyCode();
    void stopSharing();

private:
    ModpackShareManager* m_shares;
    QTreeWidget* m_tree;
    QLabel* m_code_label;
    QLabel* m_hint;
    QLineEdit* m_code;
    QPushButton* m_copy;
    QPushButton* m_stop;
};
