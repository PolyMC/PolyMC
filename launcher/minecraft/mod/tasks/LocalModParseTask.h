#pragma once

#include <QFileInfo>
#include <QObject>

#include <atomic>

#include "minecraft/mod/ModDetails.h"
#include "minecraft/mod/Resource.h"

#include "tasks/Task.h"

class LocalModParseTask : public Task
{
    Q_OBJECT
public:
    struct Result
    {
        ModDetails details;
    };
    [[nodiscard]] Result& result() noexcept
    {
        return m_result;
    }
    [[nodiscard]] const Result& result() const noexcept
    {
        return m_result;
    }

    [[nodiscard]] bool canAbort() const override
    {
        return true;
    }
    bool abort() override;

    LocalModParseTask(int token, ResourceType type, const QFileInfo& file);
    void executeTask() override;

    const QLoggingCategory& logCategory() const override
    {
        return lcModParse();
    }

    [[nodiscard]] int token() const
    {
        return m_token;
    }

private:
    void processAsZip();
    void processAsFolder();
    void processAsLitemod();

private:
    int m_token;
    ResourceType m_type;
    QFileInfo m_modFile;
    Result m_result;

    std::atomic<bool> m_aborted = false;
};
