#include "BrightTheme.h"

#include <QObject>

using namespace Qt::StringLiterals;

QString BrightTheme::id()
{
    return u"bright"_s;
}

QString BrightTheme::name()
{
    return QObject::tr("Bright");
}

bool BrightTheme::hasColorScheme()
{
    return true;
}

QPalette BrightTheme::colorScheme()
{
    QPalette bright_palette;
    bright_palette.setColor(QPalette::Window, QColor(255, 255, 255));
    bright_palette.setColor(QPalette::WindowText, QColor(17, 17, 17));
    bright_palette.setColor(QPalette::Base, QColor(250, 250, 250));
    bright_palette.setColor(QPalette::AlternateBase, QColor(240, 240, 240));
    bright_palette.setColor(QPalette::ToolTipBase, QColor(17, 17, 17));
    bright_palette.setColor(QPalette::ToolTipText, QColor(255, 255, 255));
    bright_palette.setColor(QPalette::Text, Qt::black);
    bright_palette.setColor(QPalette::Button, QColor(249, 249, 249));
    bright_palette.setColor(QPalette::ButtonText, Qt::black);
    bright_palette.setColor(QPalette::BrightText, Qt::red);
    bright_palette.setColor(QPalette::Link, QColor(37, 137, 164));
    bright_palette.setColor(QPalette::Highlight, QColor(137, 207, 84));
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    bright_palette.setColor(QPalette::Accent, QColor(137, 207, 84));
#endif
    bright_palette.setColor(QPalette::HighlightedText, Qt::black);
    bright_palette.setColor(QPalette::PlaceholderText, QColor(115, 115, 115));
    return fadeInactive(bright_palette, fadeAmount(), fadeColor());
}

double BrightTheme::fadeAmount()
{
    return 0.5;
}

QColor BrightTheme::fadeColor()
{
    return QColor(255, 255, 255);
}

Qt::ColorScheme BrightTheme::themeColorScheme()
{
    return Qt::ColorScheme::Light;
}

bool BrightTheme::hasStyleSheet()
{
    return false;
}

QString BrightTheme::appStyleSheet()
{
    return QString();
}
