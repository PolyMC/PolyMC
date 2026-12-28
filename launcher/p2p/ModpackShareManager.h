// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QObject>
#include <QString>

#include <memory>
#include <vector>

#include "ModpackShareTask.h"

// One shared modpack, owned by the ModpackShareManager
class ModpackShare : public QObject
{
    Q_OBJECT

public:
    enum class State
    {
        Connecting,
        Online,
        Failed
    };

    void start(const QString& pack_path, Iroh::Network network);
    // Deletes the folder and this object once nobody uses the pack any more
    void stopAndDelete(const QString& folder);

    // Also the name of its folder
    QString id;
    QString name;
    QString fileName;
    bool permanent = false;
    ModpackShareIdentity identity;

    State state = State::Connecting;
    QString error;
    // Empty until it is online
    QString code;
    int activeDownloads = 0;
    int completedDownloads = 0;
    std::unique_ptr<ModpackShareTask> task;

Q_SIGNALS:
    void changed();

private:
    void onCodeReady(const QString& new_code);
    void onDownloadsChanged(int active, int completed);
    void onFailed(const QString& reason);
    void onStopped();

private:
    QString m_deleted_folder;
};

// Keeps modpacks shared in the background. Permanent shares are saved and get
// the same share code every time the launcher runs, temporary ones end with it.
class ModpackShareManager : public QObject
{
    Q_OBJECT

public:
    ModpackShareManager(QString folder, Iroh::Network network,
                        QObject* parent = nullptr);
    ~ModpackShareManager() override;

    // Resumes the permanent shares and deletes what temporary ones left behind
    void load();

    // Creates a new folder for a pack and returns the path to export it to, or
    // an empty string on failure. Pass the path to add() or discard().
    QString createPackPath(const QString& file_name);
    void discard(const QString& pack_path);

    // Starts sharing the pack and returns the ID of the share. Returns an empty
    // string if a permanent share couldn't be saved.
    QString add(const QString& pack_path, const QString& name, bool permanent);
    // Stops sharing and deletes the pack
    void remove(const QString& id);

    const std::vector<std::unique_ptr<ModpackShare>>& shares() const
    {
        return m_shares;
    }
    // Null if there is none
    const ModpackShare* find(const QString& id) const;

Q_SIGNALS:
    void changed();

private:
    void start(ModpackShare& share);
    bool save() const;
    QString indexPath() const;

private:
    const QString m_folder;
    const Iroh::Network m_network;
    std::vector<std::unique_ptr<ModpackShare>> m_shares;
};
