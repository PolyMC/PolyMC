#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

#include <pmc/Result.h>

struct ApplicationMessage
{
    QString command;
    QMap<QString, QString> args;

    QByteArray serialize() const noexcept;
    [[nodiscard]] Result<> parse(const QByteArray& input) noexcept;
};
