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

void MCEditTool::setPath(const QString& path)
{
    m_settings->set(u"MCEditPath"_s, path);
}

QString MCEditTool::path() const
{
    return m_settings->get(u"MCEditPath"_s).toString();
}

bool MCEditTool::check(const QString& path, QString& error) const
{
    if (path.isEmpty())
    {
        error = QObject::tr("Path is empty");
        return false;
    }
    const QDir dir(path);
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

QString MCEditTool::getProgramPath() const
{
#ifdef Q_OS_MACOS
    return path();
#else
    const QString mcedit_path = path();
    if (mcedit_path.isEmpty())
    {
        return QString();
    }
    const QDir mcedit_dir(mcedit_path);
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    if (mcedit_dir.exists(u"mcedit.sh"_s))
    {
        return mcedit_dir.absoluteFilePath(u"mcedit.sh"_s);
    }
    else if (mcedit_dir.exists(u"mcedit.py"_s))
    {
        return mcedit_dir.absoluteFilePath(u"mcedit.py"_s);
    }
    return QString();
#elif defined(Q_OS_WIN32)
    if (mcedit_dir.exists(u"mcedit.exe"_s))
    {
        return mcedit_dir.absoluteFilePath(u"mcedit.exe"_s);
    }
    else if (mcedit_dir.exists(u"mcedit2.exe"_s))
    {
        return mcedit_dir.absoluteFilePath(u"mcedit2.exe"_s);
    }
    return QString();
#else
    return QString();
#endif
#endif
}
