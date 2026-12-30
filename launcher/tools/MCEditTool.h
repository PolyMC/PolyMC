#pragma once

#include <QString>
#include <pmc/Result.h>
#include "settings/SettingsObject.h"

class MCEditTool
{
public:
    MCEditTool(SettingsObjectPtr settings);
    QString path() const;
    [[nodiscard]] Result<> check(const QString& path) const;
    QString getProgramPath() const;

private:
    SettingsObjectPtr m_settings;
};
