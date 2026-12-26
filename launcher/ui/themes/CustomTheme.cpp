#include "CustomTheme.h"
#include "Logging.h"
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

QColor readColor(const QJsonObject& colors, const QString& key)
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

void readAndSetColor(const QJsonObject& colors, QPalette& palette,
                     QPalette::ColorRole role, const QString& key)
{
    const QColor color = readColor(colors, key);
    if (color.isValid())
    {
        palette.setColor(role, color);
    }
    else
    {
        qCDebug(lcLauncher) << "Color value for" << key << "was not present.";
    }
}

void insertColor(QJsonObject& colors, const QPalette& palette,
                 QPalette::ColorRole role, const QString& key)
{
    colors.insert(key, palette.color(role).name());
}

Result<> parseThemeJson(const QString& path, QPalette& palette, double& amount,
                        QColor& color, QString& name, QString& widgets)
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
    readAndSetColor(colors_root, palette, QPalette::Window, u"Window"_s);
    readAndSetColor(colors_root, palette, QPalette::WindowText,
                    u"WindowText"_s);
    readAndSetColor(colors_root, palette, QPalette::Base, u"Base"_s);
    readAndSetColor(colors_root, palette, QPalette::AlternateBase,
                    u"AlternateBase"_s);
    readAndSetColor(colors_root, palette, QPalette::ToolTipBase,
                    u"ToolTipBase"_s);
    readAndSetColor(colors_root, palette, QPalette::ToolTipText,
                    u"ToolTipText"_s);
    readAndSetColor(colors_root, palette, QPalette::Text, u"Text"_s);
    readAndSetColor(colors_root, palette, QPalette::Button, u"Button"_s);
    readAndSetColor(colors_root, palette, QPalette::ButtonText,
                    u"ButtonText"_s);
    readAndSetColor(colors_root, palette, QPalette::BrightText,
                    u"BrightText"_s);
    readAndSetColor(colors_root, palette, QPalette::Link, u"Link"_s);
    readAndSetColor(colors_root, palette, QPalette::Highlight, u"Highlight"_s);
    readAndSetColor(colors_root, palette, QPalette::HighlightedText,
                    u"HighlightedText"_s);

    // fade
    const QColor parsed_fade_color = readColor(colors_root, u"fadeColor"_s);
    if (parsed_fade_color.isValid())
    {
        color = parsed_fade_color;
    }
    amount = Json::ensureDouble(colors_root, "fadeAmount", amount);
    return {};
}

bool readThemeJson(const QString& path, QPalette& palette, double& amount,
                   QColor& color, QString& name, QString& widgets)
{
    const QFileInfo path_info(path);
    if (!path_info.exists() || !path_info.isFile())
    {
        qCDebug(lcLauncher) << "No theme json present.";
        return false;
    }
    if (const auto res =
            parseThemeJson(path, palette, amount, color, name, widgets);
        !res)
    {
        qCWarning(lcLauncher) << "Couldn't load theme json: " << res.error();
        return false;
    }
    return true;
}

bool writeThemeJson(const QString& path, const QPalette& palette, double amount,
                    QColor color, const QString& name, const QString& widgets)
{
    QJsonObject root_object;
    root_object.insert(u"name"_s, name);
    root_object.insert(u"widgets"_s, widgets);

    QJsonObject colors_object;
    // palette
    insertColor(colors_object, palette, QPalette::Window, u"Window"_s);
    insertColor(colors_object, palette, QPalette::WindowText, u"WindowText"_s);
    insertColor(colors_object, palette, QPalette::Base, u"Base"_s);
    insertColor(colors_object, palette, QPalette::AlternateBase,
                u"AlternateBase"_s);
    insertColor(colors_object, palette, QPalette::ToolTipBase,
                u"ToolTipBase"_s);
    insertColor(colors_object, palette, QPalette::ToolTipText,
                u"ToolTipText"_s);
    insertColor(colors_object, palette, QPalette::Text, u"Text"_s);
    insertColor(colors_object, palette, QPalette::Button, u"Button"_s);
    insertColor(colors_object, palette, QPalette::ButtonText, u"ButtonText"_s);
    insertColor(colors_object, palette, QPalette::BrightText, u"BrightText"_s);
    insertColor(colors_object, palette, QPalette::Link, u"Link"_s);
    insertColor(colors_object, palette, QPalette::Highlight, u"Highlight"_s);
    insertColor(colors_object, palette, QPalette::HighlightedText,
                u"HighlightedText"_s);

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
    m_styleSheet = base->appStyleSheet();
    m_fadeColor = base->fadeColor();
    m_fadeAmount = base->fadeAmount();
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

    if (!readThemeJson(theme_file_path, m_palette, m_fadeAmount, m_fadeColor,
                       m_name, m_widgets))
    {
        m_name = u"Custom"_s;
        m_palette = base->colorScheme();
        m_fadeColor = base->fadeColor();
        m_fadeAmount = base->fadeAmount();
        m_widgets = base->qtTheme();

        const QFileInfo info(theme_file_path);
        if (!info.exists())
        {
            writeThemeJson(theme_file_path, m_palette, m_fadeAmount,
                           m_fadeColor, u"Custom"_s, m_widgets);
        }
    }
    else if (m_fadeColor.isValid())
    {
        m_palette = fadeInactive(m_palette, m_fadeAmount, m_fadeColor);
    }

    const QString css_file_path = FS::pathCombine(path, g_style_file);
    const QFileInfo info(css_file_path);
    if (info.isFile())
    {
        if (const auto css = FS::read(css_file_path))
        {
            // TODO: validate css?
            m_styleSheet = QString::fromUtf8(css.value());
        }
        else
        {
            qCWarning(lcLauncher)
                << "Couldn't load css:" << css.error() << "from"
                << css_file_path;
            m_styleSheet = base->appStyleSheet();
        }
    }
    else
    {
        qCDebug(lcLauncher) << "No theme css present.";
        m_styleSheet = base->appStyleSheet();
        if (const auto res = FS::write(css_file_path, m_styleSheet.toUtf8());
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
    return !m_styleSheet.isEmpty();
}

QString CustomTheme::appStyleSheet()
{
    return m_styleSheet;
}

double CustomTheme::fadeAmount()
{
    return m_fadeAmount;
}

QColor CustomTheme::fadeColor()
{
    return m_fadeColor;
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
