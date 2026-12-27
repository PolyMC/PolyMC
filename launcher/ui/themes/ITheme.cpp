#include "ITheme.h"
#include "ThemeUtils.h"
#include "rainbow.h"
#include "settings/SettingsObject.h"
#include <QApplication>
#include <QDir>
#include <QGuiApplication>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWindow>
#include "Application.h"

#include <array>

using namespace Qt::StringLiterals;

namespace
{
void blendDisabledRole(QPalette& palette, qreal bias, QColor color,
                       QPalette::ColorRole role)
{
    const QColor from = palette.color(QPalette::Active, role);
    const QColor blended = Rainbow::mix(from, color, bias);
    palette.setColor(QPalette::Disabled, role, blended);
}

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
QPalette stripAccentRole(const QPalette& source)
{
    static constexpr std::array<QPalette::ColorRole, 20> k_roles = {
        QPalette::WindowText,    QPalette::Button,
        QPalette::Light,         QPalette::Midlight,
        QPalette::Dark,          QPalette::Mid,
        QPalette::Text,          QPalette::BrightText,
        QPalette::ButtonText,    QPalette::Base,
        QPalette::Window,        QPalette::Shadow,
        QPalette::Highlight,     QPalette::HighlightedText,
        QPalette::Link,          QPalette::LinkVisited,
        QPalette::AlternateBase, QPalette::ToolTipBase,
        QPalette::ToolTipText,   QPalette::PlaceholderText,
    };
    static constexpr std::array<QPalette::ColorGroup, 3> k_groups = {
        QPalette::Active, QPalette::Inactive, QPalette::Disabled};

    QPalette result;
    for (const auto group : k_groups)
    {
        for (const auto role : k_roles)
        {
            if (source.isBrushSet(group, role))
            {
                result.setBrush(group, role, source.brush(group, role));
            }
        }
    }
    return result;
}
#endif
}  // namespace

QStyle* ITheme::createStyle()
{
    return QStyleFactory::create(qtTheme());
}

void ITheme::apply(bool)
{
    if (!hasStyleSheet() && !APPLICATION->styleSheet().isEmpty())
    {
        APPLICATION->setStyleSheet(QString());
    }

    if (QStyle* style = createStyle())
    {
        QApplication::setStyle(style);
    }

    const bool has_palette = hasColorScheme();
    QPalette palette;
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const bool use_system_accent =
        has_palette && APPLICATION->settings() &&
        APPLICATION->settings()->get(u"UseSystemAccent"_s).toBool();
#endif

    // Apply palette before updating QStyleHints::colorScheme so Qt 6.8+
    // Windows dark-frame detection (shouldApplyDarkFrame) sees the matching
    // palette lightness immediately.
    if (has_palette)
    {
        palette = colorScheme();
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
        if (use_system_accent)
        {
            QApplication::setPalette(stripAccentRole(palette));
        }
        else
        {
            if (!palette.isBrushSet(QPalette::Active, QPalette::Accent))
            {
                palette.setColor(QPalette::Accent,
                                 palette.color(QPalette::Highlight));
                blendDisabledRole(palette, fadeAmount(), fadeColor(),
                                  QPalette::Accent);
            }
            QApplication::setPalette(palette);
        }
#else
        QApplication::setPalette(palette);
#endif
    }
    else
    {
        QApplication::setPalette(QPalette());
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (QStyleHints* hints = QGuiApplication::styleHints())
    {
        const Qt::ColorScheme scheme = themeColorScheme();
        if (scheme == Qt::ColorScheme::Unknown)
        {
            hints->unsetColorScheme();
        }
        else
        {
            hints->setColorScheme(scheme);
        }
    }
#endif

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (use_system_accent)
    {
        const QColor system_accent =
            QApplication::palette().color(QPalette::Active, QPalette::Accent);
        if (system_accent.isValid() && system_accent.alpha() > 0)
        {
            ThemeUtils::applyAccentToPalette(palette, system_accent,
                                             fadeAmount(), fadeColor());
        }
        QApplication::setPalette(palette);
    }
#endif

    if (hasStyleSheet())
    {
        APPLICATION->setStyleSheet(appStyleSheet());
    }
    else if (!APPLICATION->styleSheet().isEmpty())
    {
        APPLICATION->setStyleSheet(QString());
    }
    QDir::setSearchPaths(u"theme"_s, searchPaths());

    const QColor caption = windowCaptionColor();
    const QColor border = windowBorderColor();
    const QColor title_text = windowTitleTextColor();
    const auto windows = QGuiApplication::topLevelWindows();
    for (QWindow* window : windows)
    {
        ThemeUtils::applyWin11WindowChrome(window, caption, border, title_text);
    }
}

QPalette ITheme::fadeInactive(QPalette in, qreal bias, QColor color)
{
    blendDisabledRole(in, bias, color, QPalette::Window);
    blendDisabledRole(in, bias, color, QPalette::WindowText);
    blendDisabledRole(in, bias, color, QPalette::Base);
    blendDisabledRole(in, bias, color, QPalette::AlternateBase);
    blendDisabledRole(in, bias, color, QPalette::ToolTipBase);
    blendDisabledRole(in, bias, color, QPalette::ToolTipText);
    blendDisabledRole(in, bias, color, QPalette::Text);
    blendDisabledRole(in, bias, color, QPalette::Button);
    blendDisabledRole(in, bias, color, QPalette::ButtonText);
    blendDisabledRole(in, bias, color, QPalette::BrightText);
    blendDisabledRole(in, bias, color, QPalette::Link);
    blendDisabledRole(in, bias, color, QPalette::Highlight);
    blendDisabledRole(in, bias, color, QPalette::HighlightedText);
    blendDisabledRole(in, bias, color, QPalette::PlaceholderText);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (in.isBrushSet(QPalette::Active, QPalette::Accent))
    {
        blendDisabledRole(in, bias, color, QPalette::Accent);
    }
#endif
    return in;
}
