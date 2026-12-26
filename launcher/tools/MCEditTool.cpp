#include "MCEditTool.h"

#include <QDir>
#include <QObject>

#include "settings/SettingsObject.h"

using namespace Qt::StringLiterals;

MCEditTool::MCEditTool(SettingsObjectPtr settings)
{
    settings->registerSetting(u"MCEditPath"_s);
    m_settings = settings;
}

void MCEditTool::setPath(QString& path)
{
    m_settings->set(u"MCEditPath"_s, path);
}

QString MCEditTool::path() const
{
    return m_settings->get(u"MCEditPath"_s).toString();
}

bool MCEditTool::check(const QString& toolPath, QString& error)
{
    if (toolPath.isEmpty())
    {
        error = QObject::tr("Path is empty");
        return false;
    }
    const QDir dir(toolPath);
    if (!dir.exists())
    {
        error = QObject::tr("Path does not exist");
        return false;
    }
    if (!dir.exists(u"mcedit.sh"_s) && !dir.exists(u"mcedit.py"_s) &&
        !dir.exists(u"mcedit.exe"_s) && !dir.exists(u"Contents"_s) &&
        !dir.exists(u"mcedit2.exe"_s))
    {
        error = QObject::tr("Path does not seem to be a MCEdit path");
        return false;
    }
    return true;
}

QString MCEditTool::getProgramPath()
{
#ifdef Q_OS_MACOS
    return path();
#else
    const QString mceditPath = path();
    if (mceditPath.isEmpty())
    {
        return QString();
    }
    QDir mceditDir(mceditPath);
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    if (mceditDir.exists(u"mcedit.sh"_s))
    {
        return mceditDir.absoluteFilePath(u"mcedit.sh"_s);
    }
    else if (mceditDir.exists(u"mcedit.py"_s))
    {
        return mceditDir.absoluteFilePath(u"mcedit.py"_s);
    }
    return QString();
#elif defined(Q_OS_WIN32)
    if (mceditDir.exists(u"mcedit.exe"_s))
    {
        return mceditDir.absoluteFilePath(u"mcedit.exe"_s);
    }
    else if (mceditDir.exists(u"mcedit2.exe"_s))
    {
        return mceditDir.absoluteFilePath(u"mcedit2.exe"_s);
    }
    return QString();
#else
    return QString();
#endif
#endif
}
