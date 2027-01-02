// SPDX-License-Identifier: GPL-3.0-only
/*
 *  PolyMC - Minecraft Launcher
 *  Copyright (c) 2022 Jamie Mansfield <jmansfield@cadixdev.org>
 *  Copyright (C) 2022 Sefa Eyeoglu <contact@scrumplex.net>
 *
 *  This program is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, version 3.
 *
 *  This program is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * This file incorporates work covered by the following copyright and
 * permission notice:
 *
 *      Copyright 2013-2021 MultiMC Contributors
 *
 *      Licensed under the Apache License, Version 2.0 (the "License");
 *      you may not use this file except in compliance with the License.
 *      You may obtain a copy of the License at
 *
 *          http://www.apache.org/licenses/LICENSE-2.0
 *
 *      Unless required by applicable law or agreed to in writing, software
 *      distributed under the License is distributed on an "AS IS" BASIS,
 *      WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *      See the License for the specific language governing permissions and
 *      limitations under the License.
 */

#include "ServersPage.h"
#include "Logging.h"
#include "ui_ServersPage.h"

#include "Application.h"
#include <pmc/Result.h>
#include "ui/themes/ThemeUtils.h"
#include <FileSystem.h>
#include <NBT.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/launch/MinecraftServerTarget.h>

#include <QFileSystemWatcher>
#include <QMenu>
#include <QTcpSocket>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QElapsedTimer>
#include <QDateTime>
#include <QDnsLookup>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonParseError>
#include <QHash>
#include <QQueue>
#include <QImageReader>
#include <QBuffer>
#include <QAbstractListModel>
#include <QByteArray>
#include <QColor>
#include <QDebug>
#include <QFileInfo>
#include <QIcon>
#include <QItemSelectionModel>
#include <QJsonValue>
#include <QLabel>
#include <QList>
#include <QLocale>
#include <QPixmap>
#include <QPointer>
#include <QSignalBlocker>
#include <QSize>
#include <QVariant>

#include <memory>
#include <optional>
#include <utility>

using namespace Qt::StringLiterals;

QIcon ServersPage::icon() const
{
    auto* app = qobject_cast<Application*>(QCoreApplication::instance());
    return app ? app->getThemedIcon(u"unknown_server"_s) : QIcon();
}

namespace
{
constexpr int g_column_count = 4;  // Name, Address, Players, Ping
}  // namespace

struct Server
{
    // Types
    enum class AcceptsTextures : int
    {
        ASK = 0,
        ALWAYS = 1,
        NEVER = 2
    };

    // Methods
    Server()
    {
        m_name = QObject::tr("Minecraft Server");
    }
    Server(const QString& name, const QString& address)
    {
        m_name = name;
        m_address = address;
    }
    Server(const NBT::Compound& server)
    {
        if (const auto* ip = server.find("ip", NBT::TagType::String))
        {
            m_address = ip->asString();
        }

        if (const auto* name = server.find("name", NBT::TagType::String))
        {
            m_name = name->asString();
        }

        if (const auto* icon = server.find("icon", NBT::TagType::String))
        {
            m_icon = QByteArray::fromBase64(icon->asBytes());
        }

        if (const auto* accept =
                server.find("acceptTextures", NBT::TagType::Byte))
        {
            m_acceptsTextures = accept->asByte() != 0 ? AcceptsTextures::ALWAYS
                                                      : AcceptsTextures::NEVER;
        }
    }

    void serialize(NBT::Compound& server) const
    {
        server.set("name", NBT::Tag::makeString(m_name.trimmed()));
        server.set("ip", NBT::Tag::makeString(m_address.trimmed()));
        if (!m_icon.isEmpty())
        {
            server.set("icon", NBT::Tag::makeString(m_icon.toBase64()));
        }
        if (m_acceptsTextures != AcceptsTextures::ASK)
        {
            server.set(
                "acceptTextures",
                NBT::Tag::makeByte(
                    m_acceptsTextures == AcceptsTextures::ALWAYS ? 1 : 0));
        }
    }

    void setIconBytes(const QByteArray& bytes)
    {
        m_icon = bytes;
        m_cachedIcon = QIcon();
        m_iconDecoded = false;
    }

    const QIcon& cachedIcon() const
    {
        if (!m_iconDecoded)
        {
            m_iconDecoded = true;
            if (!m_icon.isEmpty())
            {
                QPixmap pixmap;
                if (pixmap.loadFromData(m_icon))
                {
                    m_cachedIcon = QIcon(pixmap);
                }
            }
        }
        return m_cachedIcon;
    }

    // Data - persistent and user changeable
    QString m_name;
    QString m_address;
    AcceptsTextures m_acceptsTextures = AcceptsTextures::ASK;

    // Data - persistent and automatically updated
    QByteArray m_icon;
    mutable QIcon m_cachedIcon;
    mutable bool m_iconDecoded = false;

    // Data - temporary
    bool m_checked = false;
    bool m_up = false;
    QString m_motd;  // https://mctools.org/motd-creator
    int m_ping = 0;
    int m_currentPlayers = 0;
    int m_maxPlayers = 0;
    quint64 m_pingGeneration = 0;
};

Q_DECLARE_TYPEINFO(Server, Q_RELOCATABLE_TYPE);

namespace
{
[[nodiscard]] Result<NBT::Compound> parseServersDat(
    const QString& filename) noexcept
{
    PTRY_VAR(const auto input, FS::read(filename));
    PTRY_VAR(auto parsed, NBT::parse(input));
    if (!parsed.m_name.isEmpty())
    {
        return Unexpected(
            u"Unexpected non-empty root compound name in servers.dat."_s);
    }
    return std::move(parsed.m_compound);
}

[[nodiscard]] Result<> serializeServerDat(
    const QString& filename, const NBT::Compound& compound) noexcept
{
    if (!FS::ensureFilePathExists(filename))
    {
        return Unexpected(
            u"Failed to create parent directory for %1"_s.arg(filename));
    }
    auto bytes = NBT::serialize(compound);
    if (!bytes)
    {
        return Unexpected(u"Failed to serialize servers.dat: %1"_s.arg(
            bytes.error()));
    }
    if (const auto res = FS::write(filename, bytes.value()); !res)
    {
        return Unexpected(
            u"Failed to write servers.dat: %1"_s.arg(res.error()));
    }
    return {};
}

QString stripMinecraftFormatting(const QString& text)
{
    QString result;
    int i = 0;
    while (i < text.size())
    {
        if (text[i] == QChar(0xA7) && i + 1 < text.size())
        {
            i += 2;
        }
        else
        {
            result.append(text[i]);
            ++i;
        }
    }
    return result;
}
QString extractMotdText(const QJsonValue& value, int depth = 0)
{
    if (depth > 16)
    {
        return {};
    }
    if (value.isString())
    {
        return value.toString();
    }
    if (value.isArray())
    {
        QString out;
        for (const QJsonValue& item : value.toArray())
        {
            out += extractMotdText(item, depth + 1);
        }
        return out;
    }
    if (value.isObject())
    {
        const QJsonObject obj = value.toObject();
        QString out = obj.value("text"_L1).toString();
        if (obj.contains("extra"_L1))
        {
            out += extractMotdText(obj.value("extra"_L1), depth + 1);
        }
        return out;
    }
    return {};
}
}  // namespace

class ServerPinger : public QObject
{
    Q_OBJECT
public:
    static constexpr int MAX_STATUS_PACKET_SIZE = 1024 * 1024;  // 1 MB
    static constexpr int MAX_FAVICON_SIZE = 64 * 1024;          // 64 KB decoded

    explicit ServerPinger(const QString& host, quint16 port,
                          QObject* parent = nullptr)
        : QObject(parent),
          m_handshakeHost(host),
          m_connectHost(host),
          m_port(port)
    {
        m_socket = new QTcpSocket(this);
        connect(m_socket, &QTcpSocket::connected, this,
                &ServerPinger::onConnected);
        connect(m_socket, &QTcpSocket::readyRead, this,
                &ServerPinger::onReadyRead);
        connect(m_socket, &QAbstractSocket::errorOccurred, this,
                &ServerPinger::onSocketError);
        m_timeout.setSingleShot(true);
        m_timeout.setInterval(5000);
        connect(&m_timeout, &QTimer::timeout, this, &ServerPinger::onTimeout);
        m_attemptTimeout.setSingleShot(true);
        m_attemptTimeout.setInterval(1500);
        connect(&m_attemptTimeout, &QTimer::timeout, this,
                &ServerPinger::connectNext);

        m_dns =
            new QDnsLookup(QDnsLookup::SRV, u"_minecraft._tcp."_s + host, this);
        connect(m_dns, &QDnsLookup::finished, this,
                &ServerPinger::onSrvLookupDone);
    }

    ~ServerPinger() override
    {
        m_finished = true;
        m_timeout.stop();
        m_attemptTimeout.stop();
        if (m_lookupId >= 0)
        {
            QHostInfo::abortHostLookup(m_lookupId);
            m_lookupId = -1;
        }
        if (m_dns)
        {
            m_dns->abort();
        }
        if (m_socket)
        {
            m_socket->abort();
        }
    }

    void ping()
    {
        m_timeout.start();
        if (QHostAddress().setAddress(m_connectHost))
        {
            resolveAndConnect();
        }
        else
        {
            m_dns->lookup();
        }
    }

Q_SIGNALS:
    void done(bool success, int current, int max, int ping, const QString& motd,
              const QByteArray& icon);

private:
    void finish(bool success, int current = 0, int max = 0, int ping = 0,
                const QString& motd = {}, const QByteArray& icon = {})
    {
        if (m_finished)
        {
            return;
        }
        m_finished = true;
        m_timeout.stop();
        m_attemptTimeout.stop();
        m_dns->abort();
        if (m_lookupId != -1)
        {
            QHostInfo::abortHostLookup(m_lookupId);
            m_lookupId = -1;
        }
        m_socket->abort();
        Q_EMIT done(success, current, max, ping, motd, icon);
        deleteLater();
    }

    void resolveAndConnect()
    {
        QHostAddress literal;
        if (literal.setAddress(m_connectHost))
        {
            m_addresses = {literal};
            connectNext();
        }
        else
        {
            m_lookupId = QHostInfo::lookupHost(
                m_connectHost, this, &ServerPinger::onHostLookupDone);
        }
    }

private Q_SLOTS:
    void onConnected()
    {
        if (m_finished)
        {
            return;
        }
        m_attemptTimeout.stop();

        QByteArray handshake;
        writeVarInt(handshake, 0x00);
        writeVarInt(
            handshake,
            47);  // Protocol version (1.8; servers accept any for status)
        writeString(handshake, m_handshakeHost);
        handshake.append(static_cast<char>((m_port >> 8) & 0xFF));
        handshake.append(static_cast<char>(m_port & 0xFF));
        writeVarInt(handshake, 1);  // Next state: status (1)
        m_socket->write(framePacket(handshake));

        QByteArray status_request;
        writeVarInt(status_request, 0x00);
        m_socket->write(framePacket(status_request));

        m_state = WaitingStatusResponse;
    }

    void onReadyRead()
    {
        if (m_finished)
        {
            return;
        }
        constexpr qint64 max_buffer_size = MAX_STATUS_PACKET_SIZE + 5;
        const qint64 remaining = max_buffer_size - m_buffer.size();
        if (remaining <= 0)
        {
            finish(false);
            return;
        }
        m_buffer.append(m_socket->read(remaining));
        tryParsePackets();
        if (!m_finished && m_socket->bytesAvailable() > 0 &&
            m_buffer.size() >= max_buffer_size)
        {
            finish(false);
        }
    }

    void onSocketError(QAbstractSocket::SocketError)
    {
        m_attemptTimeout.stop();
        if (m_state == Idle && !m_addresses.isEmpty())
        {
            QMetaObject::invokeMethod(this, &ServerPinger::connectNext,
                                      Qt::QueuedConnection);
        }
        else
        {
            finish(false);
        }
    }

    void onHostLookupDone(const QHostInfo& info)
    {
        m_lookupId = -1;
        if (m_finished)
        {
            return;
        }

        const QList<QHostAddress> resolved = info.addresses();
        QList<QHostAddress> preferred;
        QList<QHostAddress> other;
        for (const QHostAddress& address : resolved)
        {
            if (address.protocol() == resolved.first().protocol())
            {
                preferred.append(address);
            }
            else
            {
                other.append(address);
            }
        }
        while (!preferred.isEmpty() || !other.isEmpty())
        {
            if (!preferred.isEmpty())
            {
                m_addresses.append(preferred.takeFirst());
            }
            if (!other.isEmpty())
            {
                m_addresses.append(other.takeFirst());
            }
        }
        connectNext();
    }

    void connectNext()
    {
        if (m_finished)
        {
            return;
        }
        if (m_addresses.isEmpty())
        {
            finish(false);
            return;
        }

        const QHostAddress address = m_addresses.takeFirst();
        m_socket->abort();
        m_socket->connectToHost(address, m_port);
        if (!m_addresses.isEmpty())
        {
            m_attemptTimeout.start();
        }
    }

    void onTimeout()
    {
        finish(false);
    }

    void onSrvLookupDone()
    {
        if (m_finished)
        {
            return;
        }
        if (m_dns->error() == QDnsLookup::NoError &&
            !m_dns->serviceRecords().isEmpty())
        {
            const auto record = m_dns->serviceRecords().first();
            m_connectHost = record.target();
            if (m_connectHost.endsWith(u'.'))
            {
                m_connectHost.chop(1);
            }
            m_port = record.port();
        }
        resolveAndConnect();
    }

private:
    enum State
    {
        Idle,
        WaitingStatusResponse,
        WaitingPong
    };

    static void writeVarInt(QByteArray& buffer, int value)
    {
        do
        {
            quint8 byte = static_cast<quint8>(value & 0x7F);
            value = static_cast<int>(static_cast<unsigned int>(value) >> 7);
            if (value != 0)
            {
                byte |= 0x80;
            }
            buffer.append(static_cast<char>(byte));
        } while (value != 0);
    }

    static void writeString(QByteArray& buffer, const QString& text)
    {
        const QByteArray utf8 = text.toUtf8();
        writeVarInt(buffer, utf8.size());
        buffer.append(utf8);
    }

    static QByteArray framePacket(const QByteArray& payload)
    {
        QByteArray result;
        writeVarInt(result, payload.size());
        result.append(payload);
        return result;
    }

    bool tryReadVarInt(int& pos, int& out) const
    {
        quint32 value = 0;
        int shift = 0;
        while (true)
        {
            if (pos >= m_buffer.size())
            {
                return false;
            }
            const quint8 byte = static_cast<quint8>(m_buffer.at(pos++));
            value |= static_cast<quint32>(byte & 0x7F) << shift;
            shift += 7;
            if (!(byte & 0x80))
            {
                out = static_cast<int>(value);
                return true;
            }
            if (shift >= 35)
            {
                return false;
            }
        }
    }

    void tryParsePackets()
    {
        while (!m_buffer.isEmpty() && !m_finished)
        {
            int pos = 0;
            int packet_length = 0;
            if (!tryReadVarInt(pos, packet_length))
            {
                // A length takes at most 5 bytes. Without one in that much data
                // the server is sending garbage, stop instead of buffering
                // everything it sends until the timeout.
                if (m_buffer.size() >= 5)
                {
                    finish(false);
                }
                return;
            }
            if (packet_length <= 0 || packet_length > MAX_STATUS_PACKET_SIZE)
            {
                finish(false);
                return;
            }
            if (m_buffer.size() - pos < packet_length)
            {
                return;
            }

            const int packet_end = pos + packet_length;
            do
            {
                int packet_id = 0;
                if (!tryReadVarInt(pos, packet_id))
                {
                    break;
                }

                if (m_state == WaitingStatusResponse && packet_id == 0x00)
                {
                    int json_length = 0;
                    if (!tryReadVarInt(pos, json_length) || json_length <= 0 ||
                        json_length > MAX_STATUS_PACKET_SIZE ||
                        pos + json_length > packet_end)
                    {
                        break;
                    }
                    QJsonParseError parse_error;
                    const QJsonDocument doc = QJsonDocument::fromJson(
                        QByteArray::fromRawData(m_buffer.constData() + pos,
                                                json_length),
                        &parse_error);
                    if (parse_error.error != QJsonParseError::NoError ||
                        !doc.isObject())
                    {
                        finish(false);
                        return;
                    }
                    const QJsonObject root = doc.object();

                    const QJsonValue description =
                        root.value("description"_L1);
                    m_motd = extractMotdText(description);

                    const QJsonObject players =
                        root.value("players"_L1).toObject();
                    m_currentPlayers = players.value("online"_L1).toInt();
                    m_maxPlayers = players.value("max"_L1).toInt();

                    const QString favicon = root.value("favicon"_L1).toString();
                    if (favicon.startsWith("data:image/png;base64,"_L1))
                    {
                        QByteArray decoded = QByteArray::fromBase64(
                            QStringView(favicon).sliced(22).toLatin1());
                        if (decoded.size() <= MAX_FAVICON_SIZE)
                        {
                            QBuffer favicon_buffer(&decoded);
                            favicon_buffer.open(QIODevice::ReadOnly);
                            QImageReader reader(&favicon_buffer, "PNG");
                            const QSize dimensions = reader.size();
                            if (dimensions.isValid() &&
                                dimensions.width() <= 64 &&
                                dimensions.height() <= 64 && reader.canRead())
                            {
                                m_icon = decoded;
                            }
                        }
                    }

                    QByteArray ping_payload;
                    writeVarInt(ping_payload, 0x01);
                    const qint64 timestamp =
                        QDateTime::currentMSecsSinceEpoch();
                    for (int i = 7; i >= 0; i--)
                    {
                        ping_payload.append(
                            static_cast<char>((timestamp >> (i * 8)) & 0xFF));
                    }
                    m_socket->write(framePacket(ping_payload));
                    m_pingTimer.start();
                    m_state = WaitingPong;
                }
                else if (m_state == WaitingPong && packet_id == 0x01)
                {
                    const int ping_ms =
                        static_cast<int>(m_pingTimer.elapsed());
                    finish(true, m_currentPlayers, m_maxPlayers, ping_ms,
                           m_motd, m_icon);
                    return;
                }
            } while (0);

            m_buffer.remove(0, packet_end);
        }
    }

    QTcpSocket* m_socket;
    QDnsLookup* m_dns;
    QTimer m_timeout;
    QTimer m_attemptTimeout;
    QList<QHostAddress> m_addresses;
    int m_lookupId = -1;
    QElapsedTimer m_pingTimer;
    QString m_handshakeHost;
    QString m_connectHost;
    quint16 m_port;
    QByteArray m_buffer;
    State m_state = Idle;
    bool m_finished = false;
    QString m_motd;
    QByteArray m_icon;
    int m_currentPlayers = 0;
    int m_maxPlayers = 0;
};

class ServersModel : public QAbstractListModel
{
    Q_OBJECT
public:
    explicit ServersModel(const QString& path, QObject* parent = nullptr)
        : QAbstractListModel(parent)
    {
        m_path = path;
        m_watcher = new QFileSystemWatcher(this);
        connect(m_watcher, &QFileSystemWatcher::directoryChanged, this,
                &ServersModel::dirChanged);
        m_saveTimer.setSingleShot(true);
        m_saveTimer.setInterval(5000);
        connect(&m_saveTimer, &QTimer::timeout, this,
                &ServersModel::save_internal);

        m_pingStaggerTimer.setInterval(100);
        connect(&m_pingStaggerTimer, &QTimer::timeout, this,
                &ServersModel::pingNextBatch);
    }
    virtual ~ServersModel() {}

    void observe()
    {
        if (m_observed)
        {
            return;
        }
        m_observed = true;

        if (!m_loaded)
        {
            load();
        }

        updateFSObserver();
    }

    void unobserve()
    {
        if (!m_observed)
        {
            return;
        }
        m_observed = false;

        updateFSObserver();
    }

    void lock()
    {
        if (m_locked)
        {
            return;
        }
        saveNow();

        m_locked = true;
        updateFSObserver();
    }

    void unlock()
    {
        if (!m_locked)
        {
            return;
        }
        m_locked = false;

        updateFSObserver();
    }

    bool isLoaded() const noexcept
    {
        return m_loaded;
    }

    const QString& loadError() const noexcept
    {
        return m_loadError;
    }

    bool canModify() const noexcept
    {
        return !m_locked && m_loaded;
    }

    int addEmptyRow(int position)
    {
        if (!canModify())
        {
            return -1;
        }
        if (position < 0 || position >= rowCount())
        {
            position = rowCount();
        }
        beginInsertRows(QModelIndex(), position, position);
        m_servers.insert(position, Server());
        endInsertRows();
        scheduleSave();
        return position;
    }

    bool removeRow(int row)
    {
        if (!canModify())
        {
            return false;
        }
        if (row < 0 || row >= rowCount())
        {
            return false;
        }
        beginRemoveRows(QModelIndex(), row, row);
        m_servers.removeAt(row);
        endRemoveRows();  // does absolutely nothing, the selected server stays
                          // as the next line...
        scheduleSave();
        return true;
    }

    bool moveUp(int row)
    {
        if (!canModify())
        {
            return false;
        }
        if (row <= 0 || row >= rowCount())
        {
            return false;
        }
        beginMoveRows(QModelIndex(), row, row, QModelIndex(), row - 1);
        m_servers.swapItemsAt(row - 1, row);
        endMoveRows();
        scheduleSave();
        return true;
    }

    bool moveDown(int row)
    {
        if (!canModify())
        {
            return false;
        }
        const int count = rowCount();
        if (row < 0 || row + 1 >= count)
        {
            return false;
        }
        beginMoveRows(QModelIndex(), row, row, QModelIndex(), row + 2);
        m_servers.swapItemsAt(row + 1, row);
        endMoveRows();
        scheduleSave();
        return true;
    }

    QVariant headerData(int section, Qt::Orientation orientation,
                        int role) const override
    {
        if (section < 0 || section >= g_column_count)
        {
            return QVariant();
        }

        if (role == Qt::DisplayRole)
        {
            switch (section)
            {
                case 0:
                    return tr("Name");
                case 1:
                    return tr("Address");
                case 2:
                    return tr("Players");
                case 3:
                    return tr("Ping");
            }
        }

        return QAbstractListModel::headerData(section, orientation, role);
    }

    virtual QVariant data(const QModelIndex& index,
                          int role = Qt::DisplayRole) const override
    {
        if (!index.isValid())
        {
            return QVariant();
        }

        const int row = index.row();
        const int column = index.column();
        if (column < 0 || column >= g_column_count)
        {
            return QVariant();
        }

        if (row < 0 || row >= m_servers.size())
        {
            return QVariant();
        }

        switch (column)
        {
            case 0:
                switch (role)
                {
                    case Qt::DecorationRole:
                    {
                        const QIcon& icon = m_servers[row].cachedIcon();
                        if (!icon.isNull())
                        {
                            return icon;
                        }
                        auto* app = qobject_cast<Application*>(
                            QCoreApplication::instance());
                        return app ? app->getThemedIcon(u"unknown_server"_s)
                                   : QIcon();
                    }
                    case Qt::DisplayRole:
                        return m_servers[row].m_name;
                    case Qt::ToolTipRole:
                        if (m_servers[row].m_checked &&
                            !m_servers[row].m_motd.isEmpty())
                        {
                            return stripMinecraftFormatting(
                                m_servers[row].m_motd);
                        }
                        return QVariant();
                    default:
                        return QVariant();
                }
            case 1:
                switch (role)
                {
                    case Qt::DisplayRole:
                        return m_servers[row].m_address;
                    default:
                        return QVariant();
                }
            case 2:
                switch (role)
                {
                    case Qt::DisplayRole:
                        if (!m_servers[row].m_checked)
                        {
                            return QVariant();
                        }
                        if (!m_servers[row].m_up)
                        {
                            return tr("Offline");
                        }
                        return tr("%1 / %2 players")
                            .arg(QLocale().toString(
                                m_servers[row].m_currentPlayers))
                            .arg(QLocale().toString(
                                m_servers[row].m_maxPlayers));
                    case Qt::ForegroundRole:
                    {
                        if (!m_servers[row].m_checked || !m_servers[row].m_up)
                        {
                            return QVariant();
                        }
                        const QColor base =
                            QApplication::palette().color(QPalette::Base);
                        if (m_servers[row].m_currentPlayers == 0)
                        {
                            return ThemeUtils::ensureContrast(QColor(Qt::gray),
                                                              base, 4.5);
                        }
                        if (m_servers[row].m_currentPlayers >=
                            m_servers[row].m_maxPlayers)
                        {
                            return ThemeUtils::ensureContrast(QColor(Qt::red),
                                                              base, 4.5);
                        }
                        return ThemeUtils::ensureContrast(QColor(0, 180, 0),
                                                          base, 4.5);
                    }
                    default:
                        return QVariant();
                }
            case 3:
                switch (role)
                {
                    case Qt::DisplayRole:
                        if (!m_servers[row].m_checked || !m_servers[row].m_up)
                        {
                            return QVariant();
                        }
                        return tr("%1 ms").arg(m_servers[row].m_ping);
                    case Qt::ForegroundRole:
                    {
                        if (!m_servers[row].m_checked || !m_servers[row].m_up)
                        {
                            return QVariant();
                        }
                        const QColor base =
                            QApplication::palette().color(QPalette::Base);
                        const int ping = m_servers[row].m_ping;
                        if (ping < 80)
                        {
                            return ThemeUtils::ensureContrast(QColor(0, 180, 0),
                                                              base, 4.5);
                        }
                        if (ping < 150)
                        {
                            return ThemeUtils::ensureContrast(
                                QColor(200, 160, 0), base, 4.5);
                        }
                        if (ping < 200)
                        {
                            return ThemeUtils::ensureContrast(
                                QColor(255, 140, 0), base, 4.5);
                        }
                        return ThemeUtils::ensureContrast(QColor(Qt::red), base,
                                                          4.5);
                    }
                    default:
                        return QVariant();
                }
            default:
                return QVariant();
        }
    }

    virtual int rowCount(
        const QModelIndex& /*parent*/ = QModelIndex()) const override
    {
        return m_servers.size();
    }
    int columnCount(const QModelIndex& /*parent*/) const override
    {
        return g_column_count;
    }

    Server* at(int index)
    {
        if (index < 0 || index >= rowCount())
        {
            return nullptr;
        }
        return &m_servers[index];
    }

    void setName(int row, const QString& name)
    {
        if (!canModify())
        {
            return;
        }
        auto* server = at(row);
        if (!server || server->m_name == name)
        {
            return;
        }
        server->m_name = name;
        Q_EMIT dataChanged(index(row, 0), index(row, g_column_count - 1));
        scheduleSave();
    }

    void setAddress(int row, const QString& address)
    {
        if (!canModify())
        {
            return;
        }
        auto* server = at(row);
        if (!server || server->m_address == address)
        {
            return;
        }
        server->m_address = address;
        Q_EMIT dataChanged(index(row, 0), index(row, g_column_count - 1));
        scheduleSave();
    }

    void setAcceptsTextures(int row, Server::AcceptsTextures textures)
    {
        if (!canModify())
        {
            return;
        }
        auto* server = at(row);
        if (!server || server->m_acceptsTextures == textures)
        {
            return;
        }
        server->m_acceptsTextures = textures;
        Q_EMIT dataChanged(index(row, 0), index(row, g_column_count - 1));
        scheduleSave();
    }

    void load()
    {
        cancelSave();
        beginResetModel();
        QList<Server> servers;
        bool loaded = true;
        QString load_error;
        const QString path = serversPath();
        const QFileInfo info(path);
        if (info.exists() || info.isSymLink())
        {
            if (auto servers_dat = parseServersDat(path); servers_dat)
            {
                if (const NBT::Tag* list_tag =
                        servers_dat.value().find("servers"))
                {
                    const auto* list = list_tag->asList();
                    if (!list ||
                        (!list->m_elements.empty() &&
                         list->m_element_type != NBT::TagType::Compound))
                    {
                        loaded = false;
                        load_error =
                            tr("Invalid 'servers' entry in servers.dat.");
                    }
                    else
                    {
                        for (const auto& entry : list->m_elements)
                        {
                            if (const auto* server_tag = entry.asCompound())
                            {
                                servers.append(Server(*server_tag));
                            }
                        }
                    }
                }
            }
            else
            {
                loaded = false;
                load_error = servers_dat.error();
                qCWarning(lcLauncher)
                    << "Failed to load servers.dat:" << load_error;
            }
        }
        m_servers.swap(servers);
        m_loaded = loaded;
        m_loadError = std::move(load_error);
        updateServersDatStamp();
        endResetModel();
        updateFSObserver();
    }

    void saveNow()
    {
        if (saveIsScheduled())
        {
            save_internal();
        }
    }

    void pingServer(int row)
    {
        if (row < 0 || row >= m_servers.size())
        {
            return;
        }

        const QPersistentModelIndex persistent_index(index(row, 0));
        const quint64 generation = ++m_servers[row].m_pingGeneration;

        m_servers[row].m_checked = false;
        m_servers[row].m_up = false;
        Q_EMIT dataChanged(index(row, 0), index(row, g_column_count - 1));

        const QString address = m_servers[row].m_address.trimmed();
        if (address.isEmpty())
        {
            return;
        }

        const auto target = MinecraftServerTarget::parse(address);

        auto* pinger = new ServerPinger(target.address, target.port, this);
        m_pendingPings.insert(pinger,
                              PendingPing{persistent_index, generation});
        connect(pinger, &ServerPinger::done, this, &ServersModel::onPingDone);
        connect(pinger, &QObject::destroyed, this,
                &ServersModel::onPingerDestroyed);
        pinger->ping();
    }

    void pingAll()
    {
        m_pingQueue.clear();
        for (int i = 0; i < m_servers.size(); i++)
        {
            m_pingQueue.enqueue(QPersistentModelIndex(index(i, 0)));
        }
        if (!m_pingStaggerTimer.isActive())
        {
            pingNextBatch();
        }
    }

public Q_SLOTS:
    void dirChanged(const QString& path)
    {
        const QFileInfo info(serversPath());
        const bool exists = info.exists() || info.isSymLink();
        const qint64 mtime =
            info.exists() ? info.lastModified().toMSecsSinceEpoch() : -1;
        const qint64 size = info.exists() ? info.size() : -1;
        if (exists == m_servers_dat_exists && mtime == m_servers_dat_mtime &&
            size == m_servers_dat_size)
        {
            return;
        }
        qCDebug(lcLauncher) << "Changed:" << path;
        load();
    }

private Q_SLOTS:
    void save_internal()
    {
        constexpr int k_max_save_retries = 3;
        cancelSave();
        if (!m_loaded)
        {
            return;
        }
        const QString path = serversPath();
        qCDebug(lcLauncher) << "Server list about to be saved to" << path;

        NBT::Compound out;
        NBT::List list;
        for (const auto& server : std::as_const(m_servers))
        {
            NBT::Compound server_nbt;
            server.serialize(server_nbt);
            list.append(NBT::Tag::makeCompound(std::move(server_nbt)));
        }
        out.set("servers", NBT::Tag::makeList(std::move(list)));

        if (const auto res = serializeServerDat(path, out); !res)
        {
            ++m_save_retries;
            if (m_save_retries < k_max_save_retries)
            {
                qCWarning(lcLauncher)
                    << "Failed to save server list:" << path << ":"
                    << res.error() << "Will try again.";
                scheduleSave();
            }
            else
            {
                qCWarning(lcLauncher)
                    << "Failed to save server list after" << m_save_retries
                    << "attempts:" << path << ":" << res.error();
            }
            return;
        }
        m_save_retries = 0;
        updateServersDatStamp();
    }

private:
    void scheduleSave()
    {
        if (!m_loaded)
        {
            qCDebug(lcLauncher) << "Server list should never save if it didn't "
                        "successfully load, path:"
                     << m_path;
            return;
        }
        if (!m_dirty)
        {
            m_dirty = true;
            qCDebug(lcLauncher) << "Server list save is scheduled for" << m_path;
        }
        m_saveTimer.start();
    }

    void cancelSave()
    {
        m_dirty = false;
        m_saveTimer.stop();
    }

    bool saveIsScheduled() const
    {
        return m_dirty;
    }

    void onPingDone(bool success, int current, int max, int ping,
                    const QString& motd, const QByteArray& icon)
    {
        auto it = m_pendingPings.find(sender());
        if (it == m_pendingPings.end())
        {
            return;
        }
        const PendingPing pending = it.value();
        m_pendingPings.erase(it);

        if (!pending.target.isValid())
        {
            return;
        }
        const int row = pending.target.row();
        if (m_servers[row].m_pingGeneration != pending.generation)
        {
            return;
        }
        m_servers[row].m_checked = true;
        m_servers[row].m_up = success;
        m_servers[row].m_currentPlayers = current;
        m_servers[row].m_maxPlayers = max;
        m_servers[row].m_ping = ping;
        m_servers[row].m_motd = motd;
        if (!icon.isEmpty() && icon != m_servers[row].m_icon)
        {
            m_servers[row].setIconBytes(icon);
            // While the game runs it owns servers.dat, writing our
            // copy then could undo its changes
            if (canModify())
            {
                scheduleSave();
            }
        }
        Q_EMIT dataChanged(index(row, 0), index(row, g_column_count - 1));
    }

    void onPingerDestroyed(QObject* object)
    {
        m_pendingPings.remove(object);
    }

    void updateFSObserver()
    {
        const bool observing_fs = m_watcher->directories().contains(m_path);
        if (m_observed && (m_locked || !m_loaded))
        {
            if (!observing_fs)
            {
                qCWarning(lcLauncher) << "Will watch" << m_path;
                if (!m_watcher->addPath(m_path))
                {
                    qCWarning(lcLauncher) << "Failed to start watching" << m_path;
                }
            }
        }
        else
        {
            if (observing_fs)
            {
                qCWarning(lcLauncher) << "Will stop watching" << m_path;
                if (!m_watcher->removePath(m_path))
                {
                    qCWarning(lcLauncher) << "Failed to stop watching" << m_path;
                }
            }
        }
    }

    QString serversPath() const
    {
        const QFileInfo info(FS::pathCombine(m_path, u"servers.dat"_s));
        return info.filePath();
    }

    void updateServersDatStamp()
    {
        const QFileInfo info(serversPath());
        m_servers_dat_exists = info.exists() || info.isSymLink();
        m_servers_dat_mtime = info.exists()
                                  ? info.lastModified().toMSecsSinceEpoch()
                                  : -1;
        m_servers_dat_size = info.exists() ? info.size() : -1;
    }

private:
    struct PendingPing
    {
        QPersistentModelIndex target;
        quint64 generation = 0;
    };

    bool m_loaded = false;
    bool m_locked = false;
    bool m_observed = false;
    bool m_dirty = false;
    bool m_servers_dat_exists = false;
    qint64 m_servers_dat_mtime = -1;
    qint64 m_servers_dat_size = -1;
    int m_save_retries = 0;
    QString m_path;
    QString m_loadError;
    QList<Server> m_servers;
    QFileSystemWatcher* m_watcher = nullptr;
    QTimer m_saveTimer;
    QQueue<QPersistentModelIndex> m_pingQueue;
    QTimer m_pingStaggerTimer;
    QHash<QObject*, PendingPing> m_pendingPings;

    static constexpr int PING_BATCH_SIZE = 3;

    void pingNextBatch()
    {
        int launched = 0;
        while (!m_pingQueue.isEmpty() && launched < PING_BATCH_SIZE)
        {
            const auto model_index = m_pingQueue.dequeue();
            if (model_index.isValid())
            {
                pingServer(model_index.row());
                launched++;
            }
        }
        if (m_pingQueue.isEmpty())
        {
            m_pingStaggerTimer.stop();
        }
        else if (!m_pingStaggerTimer.isActive())
        {
            m_pingStaggerTimer.start();
        }
    }
};

ServersPage::ServersPage(InstancePtr instance, QWidget* parent)
    : QMainWindow(parent), ui(std::make_unique<Ui::ServersPage>())
{
    ui->setupUi(this);
    m_errorLabel = new QLabel(ui->centralwidget);
    m_errorLabel->setTextFormat(Qt::PlainText);
    m_errorLabel->setWordWrap(true);
    m_errorLabel->setContentsMargins(6, 6, 6, 0);
    m_errorLabel->hide();
    ui->verticalLayout->insertWidget(0, m_errorLabel);
    connect(ui->actionAdd, &QAction::triggered, this,
            &ServersPage::onActionAddTriggered);
    connect(ui->actionRemove, &QAction::triggered, this,
            &ServersPage::onActionRemoveTriggered);
    connect(ui->actionMove_Up, &QAction::triggered, this,
            &ServersPage::onActionMoveUpTriggered);
    connect(ui->actionMove_Down, &QAction::triggered, this,
            &ServersPage::onActionMoveDownTriggered);
    connect(ui->actionJoin, &QAction::triggered, this,
            &ServersPage::onActionJoinTriggered);
    connect(ui->actionRefresh, &QAction::triggered, this,
            &ServersPage::onActionRefreshTriggered);
    m_inst = instance;
    m_model = new ServersModel(instance->gameRoot(), this);
    ui->serversView->setIconSize(QSize(64, 64));
    ui->serversView->setModel(m_model);
    ui->serversView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->serversView, &QTreeView::customContextMenuRequested, this,
            &ServersPage::ShowContextMenu);

    auto* header = ui->serversView->header();
    if (header->count())
    {
        header->setSectionResizeMode(0, QHeaderView::Stretch);
        for (int i = 1; i < header->count(); i++)
        {
            header->setSectionResizeMode(i, QHeaderView::ResizeToContents);
        }
    }

    auto* selection_model = ui->serversView->selectionModel();
    connect(selection_model, &QItemSelectionModel::currentChanged, this,
            &ServersPage::currentChanged);
    connect(m_inst.get(), &MinecraftInstance::runningStatusChanged, this,
            &ServersPage::runningStateChanged);
    connect(ui->nameLine, &QLineEdit::textEdited, this,
            &ServersPage::nameEdited);
    connect(ui->addressLine, &QLineEdit::textEdited, this,
            &ServersPage::addressEdited);
    connect(ui->resourceComboBox, &QComboBox::currentIndexChanged, this,
            &ServersPage::resourceIndexChanged);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this,
            &ServersPage::updateState);
    connect(m_model, &QAbstractItemModel::modelReset, this,
            &ServersPage::updateState);

    m_pingDebounce.setSingleShot(true);
    m_pingDebounce.setInterval(1500);
    connect(&m_pingDebounce, &QTimer::timeout, this,
            &ServersPage::onPingDebounceTimeout);

    m_locked = m_inst->isRunning();
    if (m_locked)
    {
        m_model->lock();
    }

    updateState();
}

ServersPage::~ServersPage()
{
    m_model->saveNow();
}

void ServersPage::onPingDebounceTimeout()
{
    if (m_pingDebounceTarget.isValid())
    {
        m_model->pingServer(m_pingDebounceTarget.row());
    }
}

void ServersPage::retranslate()
{
    ui->retranslateUi(this);
}

void ServersPage::ShowContextMenu(const QPoint& pos)
{
    QPointer<QMenu> menu =
        ui->toolBar->createContextMenu(this, tr("Context menu"));
    menu->exec(ui->serversView->mapToGlobal(pos));
    delete menu.data();
}

QMenu* ServersPage::createPopupMenu()
{
    QMenu* filtered_menu = QMainWindow::createPopupMenu();
    filtered_menu->removeAction(ui->toolBar->toggleViewAction());
    return filtered_menu;
}

void ServersPage::runningStateChanged(bool running)
{
    if (m_locked == running)
    {
        return;
    }
    m_locked = running;
    if (m_locked)
    {
        m_model->lock();
    }
    else
    {
        m_model->unlock();
    }
    updateState();
}

int ServersPage::currentServerRow() const
{
    const QModelIndex current =
        ui->serversView->selectionModel()->currentIndex();
    return current.isValid() ? current.row() : -1;
}

void ServersPage::currentChanged(const QModelIndex& /*current*/,
                                 const QModelIndex& /*previous*/)
{
    updateState();
}

void ServersPage::nameEdited(const QString& name)
{
    m_model->setName(currentServerRow(), name);
}

void ServersPage::addressEdited(const QString& address)
{
    const int row = currentServerRow();
    m_model->setAddress(row, address);
    ui->actionJoin->setEnabled(!m_locked && !address.trimmed().isEmpty());
    if (!address.trimmed().isEmpty())
    {
        m_pingDebounceTarget = m_model->index(row, 0);
        m_pingDebounce.start();
    }
}

void ServersPage::resourceIndexChanged(int index)
{
    if (index < static_cast<int>(Server::AcceptsTextures::ASK) ||
        index > static_cast<int>(Server::AcceptsTextures::NEVER))
    {
        return;
    }
    const auto accepts_textures = static_cast<Server::AcceptsTextures>(index);
    m_model->setAcceptsTextures(currentServerRow(), accepts_textures);
}

void ServersPage::updateState()
{
    const bool has_load_error = !m_model->loadError().isEmpty();
    const bool read_only = m_locked || !m_model->isLoaded();
    m_errorLabel->setVisible(has_load_error);
    if (has_load_error)
    {
        m_errorLabel->setText(
            tr("Could not load servers.dat (%1). Editing is disabled to avoid "
               "overwriting the file.")
                .arg(m_model->loadError()));
    }

    const int row = currentServerRow();
    const auto* server = m_model->at(row);

    const bool server_edit_enabled = server && !read_only;
    ui->addressLine->setEnabled(server_edit_enabled);
    ui->nameLine->setEnabled(server_edit_enabled);
    ui->resourceComboBox->setEnabled(server_edit_enabled);
    ui->actionMove_Up->setEnabled(server_edit_enabled && row > 0);
    ui->actionMove_Down->setEnabled(server_edit_enabled &&
                                    row + 1 < m_model->rowCount());
    ui->actionRemove->setEnabled(server_edit_enabled);
    ui->actionJoin->setEnabled(server_edit_enabled &&
                               !server->m_address.trimmed().isEmpty());

    const QSignalBlocker blocker(ui->resourceComboBox);
    if (server)
    {
        ui->addressLine->setText(server->m_address);
        ui->nameLine->setText(server->m_name);
        ui->resourceComboBox->setCurrentIndex(int(server->m_acceptsTextures));
    }
    else
    {
        ui->addressLine->setText(QString());
        ui->nameLine->setText(QString());
        ui->resourceComboBox->setCurrentIndex(0);
    }

    ui->actionAdd->setDisabled(read_only);
}

void ServersPage::openedImpl()
{
    m_model->observe();
    m_model->pingAll();
}

void ServersPage::closedImpl()
{
    m_model->unobserve();
}

void ServersPage::onActionAddTriggered()
{
    const int position = m_model->addEmptyRow(currentServerRow() + 1);
    if (position < 0)
    {
        return;
    }
    // select the new row
    ui->serversView->selectionModel()->setCurrentIndex(
        m_model->index(position), QItemSelectionModel::SelectCurrent |
                                      QItemSelectionModel::Clear |
                                      QItemSelectionModel::Rows);
}

void ServersPage::onActionRemoveTriggered()
{
    m_model->removeRow(currentServerRow());
}

void ServersPage::onActionMoveUpTriggered()
{
    m_model->moveUp(currentServerRow());
}

void ServersPage::onActionMoveDownTriggered()
{
    m_model->moveDown(currentServerRow());
}

void ServersPage::onActionJoinTriggered()
{
    const auto* server = m_model->at(currentServerRow());
    if (!server)
    {
        return;
    }
    const auto target = MinecraftServerTarget::parse(server->m_address);
    if (target.address.isEmpty())
    {
        return;
    }
    APPLICATION->launch(m_inst, true, false, nullptr,
                        std::make_shared<MinecraftServerTarget>(target));
}

void ServersPage::onActionRefreshTriggered()
{
    m_model->pingAll();
}

#include "ServersPage.moc"

#include "moc_ServersPage.cpp"
