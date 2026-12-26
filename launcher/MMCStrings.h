#pragma once

#include <QString>
#include <QStringView>
#include <QtGlobal>

namespace Strings
{
int naturalCompare(QStringView s1, QStringView s2,
                   Qt::CaseSensitivity cs) noexcept;

QString formatCount(qint64 value) noexcept;
QString formatByteSize(qint64 bytes) noexcept;
QString formatByteProgress(qint64 current, qint64 total) noexcept;
QString formatItemProgress(qint64 done, qint64 total) noexcept;
QString formatTransferSpeed(qint64 speed) noexcept;
QString formatTransferDetails(qint64 done, qint64 total, qint64 transferred,
                              qint64 capacity, qint64 speed) noexcept;
QString formatTransferStatus(QStringView prefix, qint64 count,
                             QStringView singular, QStringView plural,
                             qint64 capacity) noexcept;
}  // namespace Strings
