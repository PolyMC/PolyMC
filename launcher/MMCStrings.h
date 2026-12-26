#pragma once

#include <QString>
#include <QtGlobal>

namespace Strings
{
int naturalCompare(const QString& s1, const QString& s2,
                   Qt::CaseSensitivity cs) noexcept;

QString formatCount(qint64 value) noexcept;
QString formatByteSize(qint64 bytes) noexcept;
QString formatByteProgress(qint64 current, qint64 total) noexcept;
QString formatItemProgress(qint64 done, qint64 total) noexcept;
QString formatTransferSpeed(qint64 speed) noexcept;
QString formatTransferDetails(qint64 done, qint64 total, qint64 transferred,
                              qint64 capacity, qint64 speed) noexcept;
QString formatTransferStatus(const QString& prefix, qint64 count,
                             const QString& singular, const QString& plural,
                             qint64 capacity) noexcept;
}  // namespace Strings
