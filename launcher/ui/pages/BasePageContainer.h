#pragma once

#include <QString>

class BasePageContainer
{
public:
    virtual ~BasePageContainer() = default;
    virtual bool selectPage(QString page) = 0;
    virtual void refreshContainer() = 0;
    virtual bool requestClose() = 0;
};
