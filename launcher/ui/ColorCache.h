#pragma once

#include <QColor>
#include <QHash>

#include "MessageLevel.h"

class LogColorCache
{
public:
    LogColorCache(QColor front, QColor back);

    [[nodiscard]] QColor getFront(MessageLevel::Enum level) const;
    [[nodiscard]] QColor getBack(MessageLevel::Enum level) const;

private:
    QHash<int, QColor> m_front_colors;
    QColor m_default_front;
};
