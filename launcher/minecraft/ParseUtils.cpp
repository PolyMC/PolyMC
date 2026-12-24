#include <QDateTime>
#include <QString>
#include "ParseUtils.h"

QDateTime timeFromS3Time(QString str)
{
    return QDateTime::fromString(str, Qt::ISODate);
}

QString timeToS3Time(QDateTime time)
{
    return time.toString(QStringLiteral("yyyy-MM-ddTHH:mm:ssttt"));
}
