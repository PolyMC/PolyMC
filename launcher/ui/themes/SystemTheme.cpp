#include "SystemTheme.h"
#include "Logging.h"
#include <QApplication>
#include <QStyle>
#include <QStyleFactory>
#include <QDebug>
#include <QObject>
#include <QStringList>

using namespace Qt::StringLiterals;

SystemTheme::SystemTheme()
{
    qCDebug(lcLauncher) << "Determining System Theme...";
    const QString style_name = QApplication::style()->name();
    qCDebug(lcLauncher) << "System theme seems to be:" << style_name;
    if (!style_name.isEmpty() &&
        QStyleFactory::keys().contains(style_name, Qt::CaseInsensitive))
    {
        m_system_theme = style_name;
        qCDebug(lcLauncher) << "System theme has been determined to be:" << m_system_theme;
        return;
    }
    // fall back to fusion if we can't find the current theme.
    m_system_theme = QStringLiteral("Fusion");
    qCDebug(lcLauncher) << "System theme not found, defaulted to Fusion";
}

void SystemTheme::apply(bool initial)
{
    // if we are applying the system theme as the first theme, just don't touch
    // anything. it's for the better...
    if (initial)
    {
        return;
    }
    ITheme::apply(initial);
}

QString SystemTheme::id()
{
    return u"system"_s;
}

QString SystemTheme::name()
{
    return QObject::tr("System");
}

QString SystemTheme::qtTheme()
{
    return m_system_theme;
}

QPalette SystemTheme::colorScheme()
{
    return QPalette();
}

QString SystemTheme::appStyleSheet()
{
    return QString();
}

double SystemTheme::fadeAmount()
{
    return 0.5;
}

QColor SystemTheme::fadeColor()
{
    return QColor(128, 128, 128);
}

bool SystemTheme::hasStyleSheet()
{
    return false;
}

bool SystemTheme::hasColorScheme()
{
    return false;
}
