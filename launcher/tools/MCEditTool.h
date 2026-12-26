#pragma once

#include <QString>
#include "settings/SettingsObject.h"

class MCEditTool
{
public:
    MCEditTool(SettingsObjectPtr settings);
    void setPath(const QString& path);
    QString path() const;
    bool check(const QString& path, QString& error) const;
    QString getProgramPath() const;

private:
    SettingsObjectPtr m_settings;
};
