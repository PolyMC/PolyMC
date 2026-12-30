#pragma once

#include <QString>
#include <memory>

#include "BaseVersion.h"
#include "JavaVersion.h"

struct JavaInstall : public BaseVersion
{
    JavaInstall()
    {
    }
    JavaInstall(const QString& id, const QString& arch, const QString& path)
        : id(id), arch(arch), path(path)
    {
    }
    virtual QString descriptor()
    {
        return id.toString();
    }

    virtual QString name()
    {
        return id.toString();
    }

    virtual QString typeString() const
    {
        return arch;
    }

    int compare(const JavaInstall& other) const;

    JavaVersion id;
    QString arch;
    QString path;
    bool recommended = false;
};

using JavaInstallPtr = std::shared_ptr<JavaInstall>;
