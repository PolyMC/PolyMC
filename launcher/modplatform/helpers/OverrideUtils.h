#pragma once

#include <QString>
#include <QStringList>

namespace Override
{

/** This creates a file in `parent` that holds information about which
 *  overrides are in `path`.
 *
 *  If there's already an existing such file, it will be overwritten.
 */
void createOverrides(const QString& name, const QString& parent,
                     const QString& path);

/** This reads an existing overrides archive, returning a list of overrides.
 *
 *  If there's no such file in `parent`, it will return an empty list.
 */
QStringList readOverrides(const QString& name, const QString& parent);

}  // namespace Override
