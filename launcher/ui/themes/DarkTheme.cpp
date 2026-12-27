#include "DarkTheme.h"

#include <QObject>

using namespace Qt::StringLiterals;

QString DarkTheme::id()
{
    return u"dark"_s;
}

QString DarkTheme::name()
{
    return QObject::tr("Dark");
}

bool DarkTheme::hasColorScheme()
{
    return true;
}

QPalette DarkTheme::colorScheme()
{
    QPalette dark_palette;
    dark_palette.setColor(QPalette::Window, QColor(49, 49, 49));
    dark_palette.setColor(QPalette::WindowText, Qt::white);
    dark_palette.setColor(QPalette::Base, QColor(34, 34, 34));
    dark_palette.setColor(QPalette::AlternateBase, QColor(42, 42, 42));
    dark_palette.setColor(QPalette::ToolTipBase, QColor(34, 34, 34));
    dark_palette.setColor(QPalette::ToolTipText, Qt::white);
    dark_palette.setColor(QPalette::Text, Qt::white);
    dark_palette.setColor(QPalette::Button, QColor(48, 48, 48));
    dark_palette.setColor(QPalette::ButtonText, Qt::white);
    dark_palette.setColor(QPalette::BrightText, Qt::red);
    dark_palette.setColor(QPalette::Link, QColor(47, 163, 198));
    dark_palette.setColor(QPalette::Highlight, QColor(145, 205, 92));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    dark_palette.setColor(QPalette::Accent, QColor(145, 205, 92));
#endif
    dark_palette.setColor(QPalette::HighlightedText, Qt::black);
    dark_palette.setColor(QPalette::PlaceholderText, QColor(154, 154, 154));
    return fadeInactive(dark_palette, fadeAmount(), fadeColor());
}

double DarkTheme::fadeAmount()
{
    return 0.5;
}

QColor DarkTheme::fadeColor()
{
    return QColor(49, 49, 49);
}

Qt::ColorScheme DarkTheme::themeColorScheme()
{
    return Qt::ColorScheme::Dark;
}

bool DarkTheme::hasStyleSheet()
{
    return false;
}

QString DarkTheme::appStyleSheet()
{
    return QString();
}
