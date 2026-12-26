#include "ITheme.h"
#include "rainbow.h"
#include <QApplication>
#include <QDir>
#include <QGuiApplication>
#include <QStyleFactory>
#include <QStyleHints>
#include "Application.h"

using namespace Qt::StringLiterals;

namespace
{
void blend(QPalette& palette, qreal bias, QColor color,
           QPalette::ColorRole role)
{
    QColor from = palette.color(QPalette::Active, role);
    QColor blended = Rainbow::mix(from, color, bias);
    palette.setColor(QPalette::Disabled, role, blended);
}
}  // namespace

void ITheme::apply(bool)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    QStyleHints* hints = QGuiApplication::styleHints();
    const Qt::ColorScheme scheme = themeColorScheme();
    if (scheme == Qt::ColorScheme::Unknown)
    {
        hints->unsetColorScheme();
    }
    else
    {
        hints->setColorScheme(scheme);
    }
#endif
    QApplication::setStyle(QStyleFactory::create(qtTheme()));
    if (hasColorScheme())
    {
        QApplication::setPalette(colorScheme());
    }
    else
    {
        QApplication::setPalette(QPalette());
    }
    if (hasStyleSheet())
    {
        APPLICATION->setStyleSheet(appStyleSheet());
    }
    else
    {
        APPLICATION->setStyleSheet(QString());
    }
    QDir::setSearchPaths(u"theme"_s, searchPaths());
}

QPalette ITheme::fadeInactive(QPalette in, qreal bias, QColor color)
{
    blend(in, bias, color, QPalette::Window);
    blend(in, bias, color, QPalette::WindowText);
    blend(in, bias, color, QPalette::Base);
    blend(in, bias, color, QPalette::AlternateBase);
    blend(in, bias, color, QPalette::ToolTipBase);
    blend(in, bias, color, QPalette::ToolTipText);
    blend(in, bias, color, QPalette::Text);
    blend(in, bias, color, QPalette::Button);
    blend(in, bias, color, QPalette::ButtonText);
    blend(in, bias, color, QPalette::BrightText);
    blend(in, bias, color, QPalette::Link);
    blend(in, bias, color, QPalette::Highlight);
    blend(in, bias, color, QPalette::HighlightedText);
    return in;
}
