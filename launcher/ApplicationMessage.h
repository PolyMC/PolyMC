#pragma once

#include <QByteArray>
#include <QMap>
#include <QString>

#include "Result.h"
#include "cli/ExitCode.h"

/*
 * LocalPeer IPC messages exchanged between PolyMC processes sharing a data
 * directory (see LocalPeer and polymc(6) PEER PROTOCOL):
 *
 * Wire framing:
 *   client -> server: quint32 big-endian byte length + UTF-8 JSON ApplicationMessage
 *   server -> client: 3-byte ASCII "ack", followed (for request/reply peers) by
 *                     quint32 big-endian byte length + UTF-8 JSON ApplicationMessageReply
 *
 * Request JSON:  {"command":"<token>","args":{"<key>":"<value>",...}}
 * Reply JSON:    {"ok":bool,"exitCode":0..255,"message":"..."}
 *
 * Supported commands:
 *   activate  args: {}
 *   import    args: {"path":"<url-or-path>"}
 *   launch    args: {"id":"<id>", ["server"], ["profile"],
 *                    ["mode":"online"|"offline"|"demo"],
 *                    ["offlineName"], ["noninteractive":"true"|"false"]}
 *   kill      args: {"id":"<id>"}
 *   pause     args: {"id":"<id>"}
 *   resume    args: {"id":"<id>"}
 */
struct ApplicationMessage
{
    QString command;
    QMap<QString, QString> args;

    [[nodiscard]] QByteArray serialize() const noexcept;
    [[nodiscard]] Result<> parse(const QByteArray& input) noexcept;
};

struct ApplicationMessageReply
{
    bool ok = false;
    int exit_code = 0;
    QString message;

    [[nodiscard]] Cli::ExitCode cliExitCode() const noexcept;
    [[nodiscard]] QByteArray serialize() const noexcept;
    [[nodiscard]] Result<> parse(const QByteArray& input) noexcept;
};
