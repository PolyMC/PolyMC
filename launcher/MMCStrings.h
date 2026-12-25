#pragma once

#include <QString>
#include <QtGlobal>

namespace Strings
{
int naturalCompare(const QString& s1, const QString& s2,
                   Qt::CaseSensitivity cs);

QString formatCount(qint64 value);
QString formatByteSize(qint64 bytes);
QString formatByteProgress(qint64 current, qint64 total);
QString formatItemProgress(qint64 done, qint64 total);
QString formatTransferSpeed(qint64 speed);
QString formatTransferDetails(qint64 done, qint64 total, qint64 transferred,
                              qint64 capacity, qint64 speed);
QString formatTransferStatus(const QString& prefix, qint64 count,
                             const QString& singular, const QString& plural,
                             qint64 capacity);
}  // namespace Strings
