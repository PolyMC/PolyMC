#pragma once

#include <QFileInfo>
#include <QString>
#include <QStringList>
#include <QUrl>

/**
 * This wraps around QDesktopServices and adds workarounds where needed
 * Use this instead of QDesktopServices!
 */
namespace DesktopServices
{
/**
 * Open a path in whatever application is applicable.
 * @param ensure Make sure the path exists
 */
bool openPath(const QFileInfo& path, bool ensure = false);

/**
 * Open a path in whatever application is applicable.
 * @param ensure Make sure the path exists
 */
bool openPath(const QString& path, bool ensure = false);

/**
 * Run an application
 */
bool run(const QString& application, const QStringList& args,
         const QString& directory = QString(), qint64* pid = nullptr);

/**
 * Open the URL, most likely in a browser. Maybe.
 */
bool openUrl(const QUrl& url);
}  // namespace DesktopServices
