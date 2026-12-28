// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QDialog>
#include <QFutureWatcher>
#include <QList>
#include <QStringList>

#include "minecraft/MinecraftInstance.h"
#include "minecraft/World.h"

class QComboBox;
class QLineEdit;
class QPushButton;
class QTreeWidget;

// Packs an instance and shares it with APPLICATION->modpackShares()
class ShareInstanceDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ShareInstanceDialog(InstancePtr instance,
                                 QWidget* parent = nullptr);

    void accept() override;

    // Of the new share, once this was accepted
    QString shareId() const
    {
        return m_share_id;
    }

private:
    void nameChanged(const QString& name);
    void worldsLoaded();
    void worldsChoiceChanged();
    // Folder names
    QStringList selectedWorlds() const;
    bool share();

private:
    InstancePtr m_instance;
    QString m_share_id;
    QLineEdit* m_name;
    QComboBox* m_availability;
    QComboBox* m_worlds_choice;
    // Only visible if the user wants to choose the worlds
    QTreeWidget* m_worlds;
    QPushButton* m_share;
    QFutureWatcher<QList<World>> m_worlds_watcher;
};
