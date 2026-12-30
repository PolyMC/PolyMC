#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QJsonValue>
#include <QString>
#include <cstdint>

#include "AccountData.h"
#include <pmc/Result.h>

namespace Parsers
{
bool getDateTime(QJsonValue value, QDateTime& out);
bool getString(QJsonValue value, QString& out);
bool getNumber(QJsonValue value, double& out);
bool getNumber(QJsonValue value, int64_t& out);

[[nodiscard]] Result<Token> parseXTokenResponse(const QByteArray& data,
                                                const QString& name);
[[nodiscard]] Result<Token> parseMojangResponse(const QByteArray& data);

[[nodiscard]] Result<MinecraftProfile> parseMinecraftProfile(
    const QByteArray& data);
[[nodiscard]] Result<MinecraftProfile> parseMinecraftProfileMojang(
    const QByteArray& data);
[[nodiscard]] Result<MinecraftEntitlement> parseMinecraftEntitlements(
    const QByteArray& data);
}  // namespace Parsers
