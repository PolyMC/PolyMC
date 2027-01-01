#pragma once

#include <QString>
#include <QStringList>

#include "InstanceTask.h"
#include "Result.h"

class QWidget;

class InstanceCreationTask : public InstanceTask
{
    Q_OBJECT
public:
    enum class UpdateOutcome
    {
        Updated,
        NeedsCreation,
    };

    InstanceCreationTask();
    virtual ~InstanceCreationTask() = default;

    [[nodiscard]] Result<> applyPreCommitChanges() override;

protected:
    void executeTask() final override;

    /**
     * Tries to update an already existing instance.
     *
     * Call finishUpdate(UpdateOutcome::Updated) if the update completed
     * in-place (skipping startCreation()), finishUpdate(UpdateOutcome::NeedsCreation)
     * to proceed to startCreation(), or finishUpdate(Unexpected(reason)) on error.
     */
    virtual void startUpdate()
    {
        finishUpdate(UpdateOutcome::NeedsCreation);
    }

    /**
     * Creates a new instance and calls finishCreation() or
     * finishCreation(Unexpected(reason)) when done.
     */
    virtual void startCreation()
    {
        finishCreation(Unexpected(
            QStringLiteral("Instance creation is not implemented.")));
    }

    void finishUpdate(Result<UpdateOutcome> outcome);
    void finishCreation(Result<> result = {});
    bool promptMissingIndexFile(QWidget* parent);

protected:
    bool m_abort = false;

    QStringList m_files_to_remove;
};
