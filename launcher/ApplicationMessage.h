#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

#include "Result.h"

struct ApplicationMessage
{
    QString command;
    QMap<QString, QString> args;

    QByteArray serialize() const;
    [[nodiscard]] Result<> parse(const QByteArray& input);
};
