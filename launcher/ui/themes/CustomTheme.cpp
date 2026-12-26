#include "CustomTheme.h"
#include "Logging.h"
#include <QDebug>
#include <QFileInfo>
#include <QJsonObject>
#include <Json.h>
#include <FileSystem.h>
#include <Exception.h>

using namespace Qt::StringLiterals;

const QString themeFile = QStringLiteral("theme.json");
const QString styleFile = QStringLiteral("themeStyle.css");

namespace
{
QColor readColor(const QJsonObject& colors, QString key)
{
    auto colorValue = Json::ensureString(colors, key, QString());
    if (!colorValue.isEmpty())
    {
        QColor color(colorValue);
        if (!color.isValid())
        {
            qCWarning(lcLauncher) << "Color value" << colorValue << "for" << key
                       << "was not recognized.";
            return QColor();
        }
        return color;
    }
    return QColor();
}

void readAndSetColor(const QJsonObject& colors, QPalette& palette,
                     QPalette::ColorRole role, QString key)
{
    auto color = readColor(colors, key);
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
                 QPalette::ColorRole role, QString key)
{
    colors.insert(key, palette.color(role).name());
}
}  // namespace

static bool readThemeJson(const QString& path, QPalette& palette,
                          double& fadeAmount, QColor& fadeColor, QString& name,
                          QString& widgets)
{
    QFileInfo pathInfo(path);
    if (pathInfo.exists() && pathInfo.isFile())
    {
        try
        {
            auto doc = Json::requireDocument(path, u"Theme JSON file"_s);
            const QJsonObject root = doc.object();
            name = Json::requireString(root, "name", u"Theme name"_s);
            widgets = Json::requireString(root, "widgets", u"Qt widget theme"_s);
            auto colorsRoot =
                Json::requireObject(root, "colors", u"colors object"_s);
            // palette
            readAndSetColor(colorsRoot, palette, QPalette::Window, u"Window"_s);
            readAndSetColor(colorsRoot, palette, QPalette::WindowText,
                            u"WindowText"_s);
            readAndSetColor(colorsRoot, palette, QPalette::Base, u"Base"_s);
            readAndSetColor(colorsRoot, palette, QPalette::AlternateBase,
                            u"AlternateBase"_s);
            readAndSetColor(colorsRoot, palette, QPalette::ToolTipBase,
                            u"ToolTipBase"_s);
            readAndSetColor(colorsRoot, palette, QPalette::ToolTipText,
                            u"ToolTipText"_s);
            readAndSetColor(colorsRoot, palette, QPalette::Text, u"Text"_s);
            readAndSetColor(colorsRoot, palette, QPalette::Button, u"Button"_s);
            readAndSetColor(colorsRoot, palette, QPalette::ButtonText,
                            u"ButtonText"_s);
            readAndSetColor(colorsRoot, palette, QPalette::BrightText,
                            u"BrightText"_s);
            readAndSetColor(colorsRoot, palette, QPalette::Link, u"Link"_s);
            readAndSetColor(colorsRoot, palette, QPalette::Highlight,
                            u"Highlight"_s);
            readAndSetColor(colorsRoot, palette, QPalette::HighlightedText,
                            u"HighlightedText"_s);

            // fade
            auto parsedFadeColor = readColor(colorsRoot, u"fadeColor"_s);
            if (parsedFadeColor.isValid())
            {
                fadeColor = parsedFadeColor;
            }
            fadeAmount =
                Json::ensureDouble(colorsRoot, "fadeAmount", fadeAmount);
        }
        catch (const Exception& e)
        {
            qCWarning(lcLauncher) << "Couldn't load theme json: " << e.cause();
            return false;
        }
    }
    else
    {
        qCDebug(lcLauncher) << "No theme json present.";
        return false;
    }
    return true;
}

static bool writeThemeJson(const QString& path, const QPalette& palette,
                           double fadeAmount, QColor fadeColor, QString name,
                           QString widgets)
{
    QJsonObject rootObj;
    rootObj.insert(u"name"_s, name);
    rootObj.insert(u"widgets"_s, widgets);

    QJsonObject colorsObj;
    // palette
    insertColor(colorsObj, palette, QPalette::Window, u"Window"_s);
    insertColor(colorsObj, palette, QPalette::WindowText, u"WindowText"_s);
    insertColor(colorsObj, palette, QPalette::Base, u"Base"_s);
    insertColor(colorsObj, palette, QPalette::AlternateBase, u"AlternateBase"_s);
    insertColor(colorsObj, palette, QPalette::ToolTipBase, u"ToolTipBase"_s);
    insertColor(colorsObj, palette, QPalette::ToolTipText, u"ToolTipText"_s);
    insertColor(colorsObj, palette, QPalette::Text, u"Text"_s);
    insertColor(colorsObj, palette, QPalette::Button, u"Button"_s);
    insertColor(colorsObj, palette, QPalette::ButtonText, u"ButtonText"_s);
    insertColor(colorsObj, palette, QPalette::BrightText, u"BrightText"_s);
    insertColor(colorsObj, palette, QPalette::Link, u"Link"_s);
    insertColor(colorsObj, palette, QPalette::Highlight, u"Highlight"_s);
    insertColor(colorsObj, palette, QPalette::HighlightedText,
                u"HighlightedText"_s);

    // fade
    colorsObj.insert(u"fadeColor"_s, fadeColor.name());
    colorsObj.insert(u"fadeAmount"_s, fadeAmount);

    rootObj.insert(u"colors"_s, colorsObj);
    try
    {
        Json::write(rootObj, path);
        return true;
    }
    catch (const Exception&)
    {
        qCWarning(lcLauncher) << "Failed to write theme json to" << path;
        return false;
    }
}

CustomTheme::CustomTheme(ITheme* baseTheme, QString folder)
{
    m_id = folder;
    m_name = u"Custom"_s;
    m_palette = baseTheme->colorScheme();
    m_styleSheet = baseTheme->appStyleSheet();
    m_fadeColor = baseTheme->fadeColor();
    m_fadeAmount = baseTheme->fadeAmount();
    m_widgets = baseTheme->qtTheme();

    QString path = FS::pathCombine(u"themes"_s, m_id);
    QString pathResources = FS::pathCombine(u"themes"_s, m_id, u"resources"_s);

    qCDebug(lcLauncher) << "Loading theme" << m_id;

    if (!FS::ensureFolderPathExists(path) ||
        !FS::ensureFolderPathExists(pathResources))
    {
        qCWarning(lcLauncher) << "couldn't create folder for theme!";
        return;
    }

    auto themeFilePath = FS::pathCombine(path, themeFile);

    if (!readThemeJson(themeFilePath, m_palette, m_fadeAmount, m_fadeColor,
                       m_name, m_widgets))
    {
        m_name = u"Custom"_s;
        m_palette = baseTheme->colorScheme();
        m_fadeColor = baseTheme->fadeColor();
        m_fadeAmount = baseTheme->fadeAmount();
        m_widgets = baseTheme->qtTheme();

        QFileInfo info(themeFilePath);
        if (!info.exists())
        {
            writeThemeJson(themeFilePath, m_palette, m_fadeAmount, m_fadeColor,
                           u"Custom"_s, m_widgets);
        }
    }
    else if (m_fadeColor.isValid())
    {
        m_palette = fadeInactive(m_palette, m_fadeAmount, m_fadeColor);
    }

    auto cssFilePath = FS::pathCombine(path, styleFile);
    QFileInfo info(cssFilePath);
    if (info.isFile())
    {
        try
        {
            // TODO: validate css?
            m_styleSheet = QString::fromUtf8(FS::read(cssFilePath));
        }
        catch (const Exception& e)
        {
            qCWarning(lcLauncher) << "Couldn't load css:" << e.cause() << "from"
                       << cssFilePath;
            m_styleSheet = baseTheme->appStyleSheet();
        }
    }
    else
    {
        qCDebug(lcLauncher) << "No theme css present.";
        m_styleSheet = baseTheme->appStyleSheet();
        try
        {
            FS::write(cssFilePath, m_styleSheet.toUtf8());
        }
        catch (const Exception& e)
        {
            qCWarning(lcLauncher) << "Couldn't write css:" << e.cause() << "to"
                       << cssFilePath;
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
