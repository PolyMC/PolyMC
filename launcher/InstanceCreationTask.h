#pragma once

#include <QString>
#include <QStringList>

#include "InstanceTask.h"

class QWidget;

class InstanceCreationTask : public InstanceTask
{
    Q_OBJECT
public:
    InstanceCreationTask();
    virtual ~InstanceCreationTask() = default;

protected:
    enum class ExistingInstanceAction
    {
        CreateNew,
        UpdateExisting,
        Cancel
    };

    void executeTask() final override;

    /**
     * Tries to update an already existing instance.
     *
     * Call finishUpdate(true) if the update completed in-place (skipping
     * startCreation()), or finishUpdate(false) to proceed to startCreation().
     */
    virtual void startUpdate()
    {
        finishUpdate(false);
    }

    /**
     * Creates a new instance and calls finishCreation(succeeded) when done.
     */
    virtual void startCreation()
    {
        finishCreation(false);
    }

    void finishUpdate(bool updated);
    void finishCreation(bool succeeded);
    ExistingInstanceAction promptExistingInstanceUpdate(
        QWidget* parent, const QString& versionname) const;
    bool promptMissingIndexFile(QWidget* parent) const;

    QString getError() const
    {
        return m_error_message;
    }

protected:
    void setError(const QString& message)
    {
        m_error_message = message;
    }

protected:
    bool m_abort = false;

    QStringList m_files_to_remove;

private:
    QString m_error_message;
};
