// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include "Theme.h"

#include "Application.h"
#include "FileSystem.h"
#include "Json.h"
#include "Logging.h"
#include "OledStyle.h"
#include "ThemeUtils.h"
#include "settings/SettingsObject.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonObject>
#include <QStyle>
#include <QStyleFactory>
#include <QStyleHints>
#include <QWindow>

#include <array>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
struct PaletteRoleSpec
{
    QPalette::ColorRole m_role;
    QLatin1StringView m_key;
};

constexpr std::array<PaletteRoleSpec, 14> k_standard_roles = {{
    {QPalette::Window, "Window"_L1},
    {QPalette::WindowText, "WindowText"_L1},
    {QPalette::Base, "Base"_L1},
    {QPalette::AlternateBase, "AlternateBase"_L1},
    {QPalette::ToolTipBase, "ToolTipBase"_L1},
    {QPalette::ToolTipText, "ToolTipText"_L1},
    {QPalette::Text, "Text"_L1},
    {QPalette::Button, "Button"_L1},
    {QPalette::ButtonText, "ButtonText"_L1},
    {QPalette::BrightText, "BrightText"_L1},
    {QPalette::Link, "Link"_L1},
    {QPalette::Highlight, "Highlight"_L1},
    {QPalette::HighlightedText, "HighlightedText"_L1},
    {QPalette::PlaceholderText, "PlaceholderText"_L1},
}};

struct PaletteEntry
{
    QPalette::ColorRole m_role;
    QColor m_color;
};

void blendDisabledRole(QPalette& palette, qreal bias, const QColor& color,
                       QPalette::ColorRole role)
{
    if (!palette.isBrushSet(QPalette::Active, role))
    {
        return;
    }
    const QColor from = palette.color(QPalette::Active, role);
    palette.setColor(QPalette::Disabled, role,
                     ThemeUtils::mixColors(from, color, bias));
}

template <size_t N>
QPalette buildPalette(const std::array<PaletteEntry, N>& entries,
                      qreal fadeamount, const QColor& fadecolor)
{
    QPalette palette;
    for (const auto& entry : entries)
    {
        palette.setColor(entry.m_role, entry.m_color);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (palette.isBrushSet(QPalette::Active, QPalette::Highlight))
    {
        palette.setColor(QPalette::Accent,
                         palette.color(QPalette::Active, QPalette::Highlight));
    }
#endif
    return Theme::fadeInactive(palette, fadeamount, fadecolor);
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

QColor readCustomThemeColor(const QJsonObject& colors, QLatin1StringView key)
{
    const QString value = Json::ensureString(colors, QString(key), QString());
    if (value.isEmpty())
    {
        return {};
    }
    const QColor color(value);
    if (!color.isValid())
    {
        qCWarning(lcLauncher) << "Color value" << value << "for" << key
                              << "was not recognized.";
        return {};
    }
    return color;
}

bool readAndSetCustomColor(const QJsonObject& colors, QPalette& palette,
                           QPalette::ColorRole role, QLatin1StringView key)
{
    const QColor color = readCustomThemeColor(colors, key);
    if (color.isValid())
    {
        palette.setColor(role, color);
        return true;
    }
    qCDebug(lcLauncher) << "Color value for" << key << "was not present.";
    return false;
}

Result<> parseCustomThemeJson(const QString& path, QPalette& palette,
                              double& amount, QColor& fadecolor, QString& name,
                              QString& widgets)
{
    auto doc = Json::requireDocument(path, u"Theme JSON file"_s);
    if (!doc)
    {
        return Unexpected(std::move(doc).error());
    }
    const QJsonObject root = doc.value().object();
    auto name_res = Json::requireString(root, "name", u"Theme name"_s);
    if (!name_res)
    {
        return Unexpected(std::move(name_res).error());
    }
    auto widgets_res =
        Json::requireString(root, "widgets", u"Qt widget theme"_s);
    if (!widgets_res)
    {
        return Unexpected(std::move(widgets_res).error());
    }
    auto colors_res = Json::requireObject(root, "colors", u"colors object"_s);
    if (!colors_res)
    {
        return Unexpected(std::move(colors_res).error());
    }
    name = std::move(name_res).value();
    widgets = std::move(widgets_res).value();
    const QJsonObject colors_root = std::move(colors_res).value();

    bool has_base = false;
    bool has_text = false;
    bool has_placeholder = false;
    for (const auto& spec : k_standard_roles)
    {
        const bool present =
            readAndSetCustomColor(colors_root, palette, spec.m_role, spec.m_key);
        if (spec.m_role == QPalette::Base)
        {
            has_base = present;
        }
        else if (spec.m_role == QPalette::Text)
        {
            has_text = present;
        }
        else if (spec.m_role == QPalette::PlaceholderText)
        {
            has_placeholder = present;
        }
    }

    if (!has_placeholder && (has_base || has_text))
    {
        palette.setColor(QPalette::PlaceholderText,
                         ThemeUtils::mixColors(palette.color(QPalette::Text),
                                               palette.color(QPalette::Base),
                                               0.45));
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (!readAndSetCustomColor(colors_root, palette, QPalette::Accent,
                               "Accent"_L1))
    {
        palette.setColor(QPalette::Accent, palette.color(QPalette::Highlight));
    }
#endif

    const QColor parsed_fade = readCustomThemeColor(colors_root, "fadeColor"_L1);
    if (parsed_fade.isValid())
    {
        fadecolor = parsed_fade;
    }
    amount = Json::ensureDouble(colors_root, "fadeAmount", amount);
    return {};
}

bool readCustomThemeJson(const QString& path, QPalette& palette, double& amount,
                         QColor& fadecolor, QString& name, QString& widgets)
{
    const QFileInfo info(path);
    if (!info.exists() || !info.isFile())
    {
        qCDebug(lcLauncher) << "No theme json present.";
        return false;
    }
    if (const auto res = parseCustomThemeJson(path, palette, amount, fadecolor,
                                              name, widgets);
        !res)
    {
        qCWarning(lcLauncher) << "Couldn't load theme json: " << res.error();
        return false;
    }
    return true;
}

bool writeCustomThemeJson(const QString& path, const QPalette& palette,
                          double amount, const QColor& fadecolor,
                          const QString& name, const QString& widgets)
{
    QJsonObject root_object;
    root_object.insert(u"name"_s, name);
    root_object.insert(u"widgets"_s, widgets);

    QJsonObject colors_object;
    for (const auto& spec : k_standard_roles)
    {
        colors_object.insert(QString(spec.m_key),
                             palette.color(spec.m_role).name());
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    colors_object.insert(u"Accent"_s, palette.color(QPalette::Accent).name());
#endif
    colors_object.insert(u"fadeColor"_s, fadecolor.name());
    colors_object.insert(u"fadeAmount"_s, amount);

    root_object.insert(u"colors"_s, colors_object);
    if (const auto res = Json::write(root_object, path); !res)
    {
        qCWarning(lcLauncher)
            << "Failed to write theme json to" << path << ":" << res.error();
        return false;
    }
    return true;
}

constexpr std::array<PaletteEntry, 14> k_bright_palette = {{
    {QPalette::Window, QColor(255, 255, 255)},
    {QPalette::WindowText, QColor(17, 17, 17)},
    {QPalette::Base, QColor(250, 250, 250)},
    {QPalette::AlternateBase, QColor(240, 240, 240)},
    {QPalette::ToolTipBase, QColor(17, 17, 17)},
    {QPalette::ToolTipText, QColor(255, 255, 255)},
    {QPalette::Text, QColor(0, 0, 0)},
    {QPalette::Button, QColor(249, 249, 249)},
    {QPalette::ButtonText, QColor(0, 0, 0)},
    {QPalette::BrightText, QColor(255, 0, 0)},
    {QPalette::Link, QColor(37, 137, 164)},
    {QPalette::Highlight, QColor(137, 207, 84)},
    {QPalette::HighlightedText, QColor(0, 0, 0)},
    {QPalette::PlaceholderText, QColor(115, 115, 115)},
}};

constexpr std::array<PaletteEntry, 14> k_dark_palette = {{
    {QPalette::Window, QColor(49, 49, 49)},
    {QPalette::WindowText, QColor(255, 255, 255)},
    {QPalette::Base, QColor(34, 34, 34)},
    {QPalette::AlternateBase, QColor(42, 42, 42)},
    {QPalette::ToolTipBase, QColor(34, 34, 34)},
    {QPalette::ToolTipText, QColor(255, 255, 255)},
    {QPalette::Text, QColor(255, 255, 255)},
    {QPalette::Button, QColor(48, 48, 48)},
    {QPalette::ButtonText, QColor(255, 255, 255)},
    {QPalette::BrightText, QColor(255, 0, 0)},
    {QPalette::Link, QColor(47, 163, 198)},
    {QPalette::Highlight, QColor(145, 205, 92)},
    {QPalette::HighlightedText, QColor(0, 0, 0)},
    {QPalette::PlaceholderText, QColor(154, 154, 154)},
}};

constexpr QColor k_oled_black(0, 0, 0);
constexpr QColor k_oled_button_bg(18, 18, 18);
constexpr QColor k_oled_text(242, 242, 242);
constexpr QColor k_oled_window_border(38, 38, 38);

constexpr std::array<PaletteEntry, 17> k_oled_base_palette = {{
    {QPalette::Window, k_oled_black},
    {QPalette::WindowText, k_oled_text},
    {QPalette::Base, k_oled_black},
    {QPalette::AlternateBase, QColor(11, 11, 11)},
    {QPalette::ToolTipBase, QColor(15, 15, 15)},
    {QPalette::ToolTipText, k_oled_text},
    {QPalette::Text, k_oled_text},
    {QPalette::BrightText, QColor(255, 107, 107)},
    {QPalette::Link, QColor(88, 184, 224)},
    {QPalette::Highlight, QColor(145, 205, 92)},
    {QPalette::HighlightedText, k_oled_black},
    {QPalette::PlaceholderText, QColor(136, 136, 136)},
    {QPalette::Light, QColor(46, 46, 46)},
    {QPalette::Midlight, QColor(30, 30, 30)},
    {QPalette::Mid, QColor(38, 38, 38)},
    {QPalette::Dark, QColor(22, 22, 22)},
    {QPalette::Shadow, k_oled_black},
}};
}  // namespace

bool Theme::hasNativeWin11Style()
{
    return QStyleFactory::keys().contains("windows11"_L1, Qt::CaseInsensitive);
}

Theme Theme::system()
{
    Theme theme;
    theme.m_id = u"system"_s;
    theme.m_name_key = QT_TRANSLATE_NOOP("QObject", "System");
    theme.m_skip_initial_apply = true;
    theme.m_fade_amount = 0.5;
    theme.m_fade_color = QColor(128, 128, 128);

    qCDebug(lcLauncher) << "Determining System Theme...";
    const QString style_name = QApplication::style()->name();
    qCDebug(lcLauncher) << "System theme seems to be:" << style_name;
    if (!style_name.isEmpty() &&
        QStyleFactory::keys().contains(style_name, Qt::CaseInsensitive))
    {
        theme.m_qt_theme = style_name;
        qCDebug(lcLauncher)
            << "System theme has been determined to be:" << theme.m_qt_theme;
    }
    else
    {
        theme.m_qt_theme = u"Fusion"_s;
        qCDebug(lcLauncher) << "System theme not found, defaulted to Fusion";
    }
    return theme;
}

Theme Theme::bright()
{
    Theme theme;
    theme.m_id = u"bright"_s;
    theme.m_name_key = QT_TRANSLATE_NOOP("QObject", "Bright");
    theme.m_qt_theme = u"Fusion"_s;
    theme.m_has_color_scheme = true;
    theme.m_fade_amount = 0.5;
    theme.m_fade_color = QColor(255, 255, 255);
    theme.m_color_scheme = Qt::ColorScheme::Light;
    theme.m_palette =
        buildPalette(k_bright_palette, theme.m_fade_amount, theme.m_fade_color);
    return theme;
}

Theme Theme::dark()
{
    Theme theme;
    theme.m_id = u"dark"_s;
    theme.m_name_key = QT_TRANSLATE_NOOP("QObject", "Dark");
    theme.m_qt_theme = u"Fusion"_s;
    theme.m_has_color_scheme = true;
    theme.m_fade_amount = 0.5;
    theme.m_fade_color = QColor(49, 49, 49);
    theme.m_color_scheme = Qt::ColorScheme::Dark;
    theme.m_palette =
        buildPalette(k_dark_palette, theme.m_fade_amount, theme.m_fade_color);
    return theme;
}

Theme Theme::oled(OledVariant variant)
{
    const bool use_win11 =
        variant == OledVariant::Native && hasNativeWin11Style();
    Theme theme;
    theme.m_id = variant == OledVariant::Fusion ? u"oled_fusion"_s : u"oled"_s;
    theme.m_name_key = variant == OledVariant::Fusion
                           ? QT_TRANSLATE_NOOP("QObject", "OLED Dark (Fusion)")
                           : QT_TRANSLATE_NOOP("QObject", "OLED Dark");
    theme.m_qt_theme = use_win11 ? u"windows11"_s : u"Fusion"_s;
    theme.m_style_kind =
        use_win11 ? StyleKind::OledWin11 : StyleKind::OledFusion;
    theme.m_has_color_scheme = true;
    theme.m_fade_amount = 0.55;
    theme.m_fade_color = k_oled_black;
    theme.m_color_scheme = Qt::ColorScheme::Dark;
    theme.m_caption_color = k_oled_black;
    theme.m_border_color = k_oled_window_border;
    theme.m_title_text_color = k_oled_text;

    QPalette pal;
    for (const auto& entry : k_oled_base_palette)
    {
        pal.setColor(entry.m_role, entry.m_color);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    pal.setColor(QPalette::Accent, pal.color(QPalette::Highlight));
#endif
    if (!use_win11)
    {
        pal.setColor(QPalette::Button, k_oled_button_bg);
        pal.setColor(QPalette::ButtonText, k_oled_text);
    }
    theme.m_palette = fadeInactive(pal, theme.m_fade_amount, theme.m_fade_color);
    return theme;
}

Theme Theme::loadCustom(const Theme& base, const QString& folder)
{
    Theme theme;
    theme.m_id = folder;
    theme.m_has_color_scheme = true;
    theme.m_palette = base.colorScheme();
    theme.m_style_sheet = base.appStyleSheet();
    theme.m_fade_color = base.fadeColor();
    theme.m_fade_amount = base.fadeAmount();
    theme.m_qt_theme = base.qtTheme();
    theme.m_search_paths = {FS::pathCombine(u"themes"_s, folder, u"resources"_s)};

    const QString path = FS::pathCombine(u"themes"_s, folder);
    const QString resources_path = theme.m_search_paths.first();

    qCDebug(lcLauncher) << "Loading theme" << folder;
    if (!FS::ensureFolderPathExists(path) ||
        !FS::ensureFolderPathExists(resources_path))
    {
        qCWarning(lcLauncher) << "couldn't create folder for theme!";
        theme.m_color_scheme = ThemeUtils::isDarkPalette(theme.m_palette)
                                   ? Qt::ColorScheme::Dark
                                   : Qt::ColorScheme::Light;
        return theme;
    }

    const QString json_path = FS::pathCombine(path, u"theme.json"_s);
    if (!readCustomThemeJson(json_path, theme.m_palette, theme.m_fade_amount,
                             theme.m_fade_color, theme.m_custom_name,
                             theme.m_qt_theme))
    {
        theme.m_custom_name.clear();
        theme.m_palette = base.colorScheme();
        theme.m_fade_color = base.fadeColor();
        theme.m_fade_amount = base.fadeAmount();
        theme.m_qt_theme = base.qtTheme();

        if (!QFileInfo::exists(json_path))
        {
            writeCustomThemeJson(json_path, theme.m_palette,
                                 theme.m_fade_amount, theme.m_fade_color,
                                 u"Custom"_s, theme.m_qt_theme);
        }
    }
    else if (theme.m_fade_color.isValid())
    {
        theme.m_palette =
            fadeInactive(theme.m_palette, theme.m_fade_amount,
                         theme.m_fade_color);
    }

    theme.m_color_scheme = ThemeUtils::isDarkPalette(theme.m_palette)
                               ? Qt::ColorScheme::Dark
                               : Qt::ColorScheme::Light;

    const QString css_path = FS::pathCombine(path, u"themeStyle.css"_s);
    const QFileInfo css_info(css_path);
    if (css_info.isFile())
    {
        if (const auto css = FS::read(css_path))
        {
            theme.m_style_sheet = QString::fromUtf8(css.value());
        }
        else
        {
            qCWarning(lcLauncher)
                << "Couldn't load css:" << css.error() << "from" << css_path;
            theme.m_style_sheet = base.appStyleSheet();
        }
    }
    else
    {
        qCDebug(lcLauncher) << "No theme css present.";
        theme.m_style_sheet = base.appStyleSheet();
        if (const auto res = FS::write(css_path, theme.m_style_sheet.toUtf8());
            !res)
        {
            qCWarning(lcLauncher)
                << "Couldn't write css:" << res.error() << "to" << css_path;
        }
    }
    return theme;
}

QString Theme::name() const
{
    if (m_name_key)
    {
        return QCoreApplication::translate("QObject", m_name_key);
    }
    if (m_custom_name.isEmpty())
    {
        return QCoreApplication::translate("Theme", "Custom");
    }
    return m_custom_name;
}

QStyle* Theme::createStyle() const
{
    if (m_style_kind == StyleKind::OledWin11)
    {
        return OledStyle::create(true);
    }
    if (m_style_kind == StyleKind::OledFusion)
    {
        return OledStyle::create(false);
    }
    return QStyleFactory::create(m_qt_theme);
}

void Theme::apply(bool initial) const
{
    if (initial && m_skip_initial_apply)
    {
        return;
    }

    if (!hasStyleSheet() && !APPLICATION->styleSheet().isEmpty())
    {
        APPLICATION->setStyleSheet(QString());
    }

    if (QStyle* style = createStyle())
    {
        QApplication::setStyle(style);
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const bool use_system_accent =
        m_has_color_scheme && APPLICATION->settings() &&
        APPLICATION->settings()->get(u"UseSystemAccent"_s).toBool();
#endif

    QPalette palette;
    // Apply palette before updating QStyleHints::colorScheme so Qt 6.8+
    // Windows dark-frame detection (shouldApplyDarkFrame) sees the matching
    // palette lightness immediately.
    if (m_has_color_scheme)
    {
        palette = m_palette;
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
                blendDisabledRole(palette, m_fade_amount, m_fade_color,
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
        if (m_color_scheme == Qt::ColorScheme::Unknown)
        {
            hints->unsetColorScheme();
        }
        else
        {
            hints->setColorScheme(m_color_scheme);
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
                                             m_fade_amount, m_fade_color);
        }
        QApplication::setPalette(palette);
    }
#endif

    if (hasStyleSheet())
    {
        APPLICATION->setStyleSheet(m_style_sheet);
    }
    else if (!APPLICATION->styleSheet().isEmpty())
    {
        APPLICATION->setStyleSheet(QString());
    }
    QDir::setSearchPaths(u"theme"_s, m_search_paths);

    const auto windows = QGuiApplication::topLevelWindows();
    for (QWindow* window : windows)
    {
        ThemeUtils::applyWin11WindowChrome(window, m_caption_color,
                                           m_border_color, m_title_text_color);
    }
}

QPalette Theme::fadeInactive(QPalette in, qreal bias, const QColor& color)
{
    for (const auto& spec : k_standard_roles)
    {
        blendDisabledRole(in, bias, color, spec.m_role);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    blendDisabledRole(in, bias, color, QPalette::Accent);
#endif
    return in;
}
