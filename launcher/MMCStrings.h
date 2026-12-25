#pragma once

#include <QString>
#include <QtGlobal>

namespace Strings
{
int naturalCompare(const QString& s1, const QString& s2,
                   Qt::CaseSensitivity cs);

QString formatByteSize(qint64 bytes);
QString formatTransferSpeed(qint64 speed);
QString displayNameFromUrlOrText(const QString& text);
QString formatTransferDetails(qint64 done, qint64 total, qint64 transferred,
                              qint64 capacity, qint64 speed,
                              const QString& label);
}  // namespace Strings
