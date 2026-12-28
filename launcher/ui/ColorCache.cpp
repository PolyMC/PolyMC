#include "ColorCache.h"

#include "ui/themes/ThemeUtils.h"

using namespace Qt::StringLiterals;

namespace
{
QColor adaptLogColor(const QColor& color, const QColor& front,
                     const QColor& back, bool dark)
{
    if (!dark)
    {
        return color;
    }
    const QColor tinted = ThemeUtils::mixColors(color, front, 0.35);
    return ThemeUtils::ensureContrast(tinted, back, 4.5);
}
}  // namespace

LogColorCache::LogColorCache(QColor front, QColor back)
    : m_default_front(front)
{
    const bool dark =
        ThemeUtils::wcagLuminance(front) > ThemeUtils::wcagLuminance(back);
    m_front_colors.insert(
        static_cast<int>(MessageLevel::Launcher),
        adaptLogColor(QColor::fromString("purple"_L1), front, back, dark));
    m_front_colors.insert(
        static_cast<int>(MessageLevel::Debug),
        adaptLogColor(QColor::fromString("green"_L1), front, back, dark));
    m_front_colors.insert(
        static_cast<int>(MessageLevel::Warning),
        adaptLogColor(QColor::fromString("orange"_L1), front, back, dark));
    const QColor error_color =
        adaptLogColor(QColor::fromString("red"_L1), front, back, dark);
    m_front_colors.insert(static_cast<int>(MessageLevel::Error), error_color);
    m_front_colors.insert(static_cast<int>(MessageLevel::Fatal), error_color);
    m_front_colors.insert(static_cast<int>(MessageLevel::Message), front);
}

QColor LogColorCache::getFront(MessageLevel::Enum level) const
{
    return m_front_colors.value(static_cast<int>(level), m_default_front);
}

QColor LogColorCache::getBack(MessageLevel::Enum level) const
{
    if (level == MessageLevel::Fatal)
    {
        return QColor(Qt::black);
    }
    return QColor(Qt::transparent);
}
