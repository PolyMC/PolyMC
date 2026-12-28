#include "CustomTheme.h"
#include "Logging.h"
#include "ThemeUtils.h"
#include <QDebug>
#include <QFileInfo>
#include <QJsonObject>
#include <Json.h>
#include <FileSystem.h>
#include <utility>

using namespace Qt::StringLiterals;

namespace
{
const QString g_theme_file = QStringLiteral("theme.json");
const QString g_style_file = QStringLiteral("themeStyle.css");

QColor readCustomThemeColor(const QJsonObject& colors, const QString& key)
{
    const QString color_value = Json::ensureString(colors, key, QString());
    if (!color_value.isEmpty())
    {
        const QColor color(color_value);
        if (!color.isValid())
        {
            qCWarning(lcLauncher) << "Color value" << color_value << "for" << key
                                  << "was not recognized.";
            return QColor();
        }
        return color;
    }
    return QColor();
}

bool readAndSetCustomThemeColor(const QJsonObject& colors, QPalette& palette,
                                QPalette::ColorRole role, const QString& key)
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

void insertCustomThemeColor(QJsonObject& colors, const QPalette& palette,
                            QPalette::ColorRole role, const QString& key)
{
    colors.insert(key, palette.color(role).name());
}

Result<> parseCustomThemeJson(const QString& path, QPalette& palette,
                              double& amount, QColor& color, QString& name,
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
    auto colors_root_res =
        Json::requireObject(root, "colors", u"colors object"_s);
    if (!colors_root_res)
    {
        return Unexpected(std::move(colors_root_res).error());
    }
    name = std::move(name_res).value();
    widgets = std::move(widgets_res).value();
    const QJsonObject colors_root = std::move(colors_root_res).value();

    // palette
    readAndSetCustomThemeColor(colors_root, palette, QPalette::Window,
                               u"Window"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::WindowText,
                               u"WindowText"_s);
    const bool has_base = readAndSetCustomThemeColor(
        colors_root, palette, QPalette::Base, u"Base"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::AlternateBase,
                               u"AlternateBase"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::ToolTipBase,
                               u"ToolTipBase"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::ToolTipText,
                               u"ToolTipText"_s);
    const bool has_text = readAndSetCustomThemeColor(
        colors_root, palette, QPalette::Text, u"Text"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::Button,
                               u"Button"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::ButtonText,
                               u"ButtonText"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::BrightText,
                               u"BrightText"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::Link, u"Link"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::Highlight,
                               u"Highlight"_s);
    readAndSetCustomThemeColor(colors_root, palette, QPalette::HighlightedText,
                               u"HighlightedText"_s);

    const bool has_placeholder = readAndSetCustomThemeColor(
        colors_root, palette, QPalette::PlaceholderText, u"PlaceholderText"_s);
    if (!has_placeholder && (has_base || has_text))
    {
        palette.setColor(QPalette::PlaceholderText,
                         ThemeUtils::mixColors(palette.color(QPalette::Text),
                                               palette.color(QPalette::Base),
                                               0.45));
    }

#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    const bool has_accent = readAndSetCustomThemeColor(
        colors_root, palette, QPalette::Accent, u"Accent"_s);
    if (!has_accent)
    {
        palette.setColor(QPalette::Accent, palette.color(QPalette::Highlight));
    }
#endif

    // fade
    const QColor parsed_fade_color =
        readCustomThemeColor(colors_root, u"fadeColor"_s);
    if (parsed_fade_color.isValid())
    {
        color = parsed_fade_color;
    }
    amount = Json::ensureDouble(colors_root, "fadeAmount", amount);
    return {};
}

bool readCustomThemeJson(const QString& path, QPalette& palette, double& amount,
                         QColor& color, QString& name, QString& widgets)
{
    const QFileInfo path_info(path);
    if (!path_info.exists() || !path_info.isFile())
    {
        qCDebug(lcLauncher) << "No theme json present.";
        return false;
    }
    if (const auto res =
            parseCustomThemeJson(path, palette, amount, color, name, widgets);
        !res)
    {
        qCWarning(lcLauncher) << "Couldn't load theme json: " << res.error();
        return false;
    }
    return true;
}

bool writeCustomThemeJson(const QString& path, const QPalette& palette,
                          double amount, QColor color, const QString& name,
                          const QString& widgets)
{
    QJsonObject root_object;
    root_object.insert(u"name"_s, name);
    root_object.insert(u"widgets"_s, widgets);

    QJsonObject colors_object;
    // palette
    insertCustomThemeColor(colors_object, palette, QPalette::Window,
                           u"Window"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::WindowText,
                           u"WindowText"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::Base, u"Base"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::AlternateBase,
                           u"AlternateBase"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::ToolTipBase,
                           u"ToolTipBase"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::ToolTipText,
                           u"ToolTipText"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::Text, u"Text"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::Button,
                           u"Button"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::ButtonText,
                           u"ButtonText"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::BrightText,
                           u"BrightText"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::Link, u"Link"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::Highlight,
                           u"Highlight"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::HighlightedText,
                           u"HighlightedText"_s);
    insertCustomThemeColor(colors_object, palette, QPalette::PlaceholderText,
                           u"PlaceholderText"_s);
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    insertCustomThemeColor(colors_object, palette, QPalette::Accent,
                           u"Accent"_s);
#endif

    // fade
    colors_object.insert(u"fadeColor"_s, color.name());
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
}  // namespace

CustomTheme::CustomTheme(ITheme* base, const QString& folder)
{
    m_id = folder;
    m_name = u"Custom"_s;
    m_palette = base->colorScheme();
    m_style_sheet = base->appStyleSheet();
    m_fade_color = base->fadeColor();
    m_fade_amount = base->fadeAmount();
    m_widgets = base->qtTheme();

    const QString path = FS::pathCombine(u"themes"_s, m_id);
    const QString resources_path =
        FS::pathCombine(u"themes"_s, m_id, u"resources"_s);

    qCDebug(lcLauncher) << "Loading theme" << m_id;

    if (!FS::ensureFolderPathExists(path) ||
        !FS::ensureFolderPathExists(resources_path))
    {
        qCWarning(lcLauncher) << "couldn't create folder for theme!";
        return;
    }

    const QString theme_file_path = FS::pathCombine(path, g_theme_file);

    if (!readCustomThemeJson(theme_file_path, m_palette, m_fade_amount,
                             m_fade_color, m_name, m_widgets))
    {
        m_name = u"Custom"_s;
        m_palette = base->colorScheme();
        m_fade_color = base->fadeColor();
        m_fade_amount = base->fadeAmount();
        m_widgets = base->qtTheme();

        const QFileInfo info(theme_file_path);
        if (!info.exists())
        {
            writeCustomThemeJson(theme_file_path, m_palette, m_fade_amount,
                                 m_fade_color, u"Custom"_s, m_widgets);
        }
    }
    else if (m_fade_color.isValid())
    {
        m_palette = fadeInactive(m_palette, m_fade_amount, m_fade_color);
    }

    const QString css_file_path = FS::pathCombine(path, g_style_file);
    const QFileInfo info(css_file_path);
    if (info.isFile())
    {
        if (const auto css = FS::read(css_file_path))
        {
            // TODO: validate css?
            m_style_sheet = QString::fromUtf8(css.value());
        }
        else
        {
            qCWarning(lcLauncher)
                << "Couldn't load css:" << css.error() << "from"
                << css_file_path;
            m_style_sheet = base->appStyleSheet();
        }
    }
    else
    {
        qCDebug(lcLauncher) << "No theme css present.";
        m_style_sheet = base->appStyleSheet();
        if (const auto res = FS::write(css_file_path, m_style_sheet.toUtf8());
            !res)
        {
            qCWarning(lcLauncher)
                << "Couldn't write css:" << res.error() << "to"
                << css_file_path;
        }
    }
}

QStringList CustomTheme::searchPaths()
{
    return {FS::pathCombine(u"themes"_s, m_id, u"resources"_s)};
}

QString CustomTheme::id()
{
    return m_id;
}

QString CustomTheme::name()
{
    return m_name;
}

bool CustomTheme::hasColorScheme()
{
    return true;
}

QPalette CustomTheme::colorScheme()
{
    return m_palette;
}

bool CustomTheme::hasStyleSheet()
{
    return !m_style_sheet.isEmpty();
}

QString CustomTheme::appStyleSheet()
{
    return m_style_sheet;
}

double CustomTheme::fadeAmount()
{
    return m_fade_amount;
}

QColor CustomTheme::fadeColor()
{
    return m_fade_color;
}

Qt::ColorScheme CustomTheme::themeColorScheme()
{
    return m_palette.color(QPalette::WindowText).lightness() >
                   m_palette.color(QPalette::Window).lightness()
               ? Qt::ColorScheme::Dark
               : Qt::ColorScheme::Light;
}

QString CustomTheme::qtTheme()
{
    return m_widgets;
}
