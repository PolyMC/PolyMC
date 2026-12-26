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

#include <FileSystem.h>
#include <sstream>
#include <io/stream_reader.h>
#include <io/stream_writer.h>
#include <value.h>
#include <tag_string.h>
#include <tag_primitive.h>
#include <tag_list.h>
#include <tag_compound.h>
#include <minecraft/MinecraftInstance.h>
#include <minecraft/launch/MinecraftServerTarget.h>

#include <QFileSystemWatcher>
#include <QMenu>
#include <QTcpSocket>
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
#include <QList>
#include <QLocale>
#include <QPixmap>
#include <QPointer>
#include <QSize>
#include <QVariant>

#include <memory>
#include <string>
#include <utility>

using namespace Qt::StringLiterals;

static const int COLUMN_COUNT = 4;  // Name, Address, Players, Ping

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
    Server(nbt::tag_compound& server)
    {
        if (server.has_key("ip", nbt::tag_type::String))
        {
            std::string addressStr(server["ip"]);
            m_address = QString::fromUtf8(addressStr.c_str());
        }

        if (server.has_key("name", nbt::tag_type::String))
        {
            std::string nameStr(server["name"]);
            m_name = QString::fromUtf8(nameStr.c_str());
        }

        if (server.has_key("icon", nbt::tag_type::String))
        {
            std::string base64str(server["icon"]);
            m_icon = QByteArray::fromBase64(base64str.c_str());
        }

        if (server.has_key("acceptTextures", nbt::tag_type::Byte))
        {
            bool value = server["acceptTextures"].as<nbt::tag_byte>().get();
            if (value)
            {
                m_acceptsTextures = AcceptsTextures::ALWAYS;
            }
            else
            {
                m_acceptsTextures = AcceptsTextures::NEVER;
            }
        }
    }

    void serialize(nbt::tag_compound& server)
    {
        server.insert("name", m_name.trimmed().toUtf8().toStdString());
        server.insert("ip", m_address.trimmed().toUtf8().toStdString());
        if (m_icon.size())
        {
            server.insert("icon", m_icon.toBase64().toStdString());
        }
        if (m_acceptsTextures != AcceptsTextures::ASK)
        {
            server.insert(
                "acceptTextures",
                nbt::tag_byte(m_acceptsTextures == AcceptsTextures::ALWAYS));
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
                QPixmap px;
                if (px.loadFromData(m_icon))
                {
                    m_cachedIcon = QIcon(px);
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

static std::unique_ptr<nbt::tag_compound> parseServersDat(
    const QString& filename)
{
    try
    {
        QByteArray input = FS::read(filename);
        std::istringstream foo(std::string(input.constData(), input.size()));
        auto pair = nbt::io::read_compound(foo);

        if (pair.first != "")
        {
            return nullptr;
        }

        if (pair.second == nullptr)
        {
            return nullptr;
        }

        return std::move(pair.second);
    }
    catch (...)
    {
        return nullptr;
    }
}

static bool serializeServerDat(const QString& filename,
                               nbt::tag_compound* levelInfo)
{
    try
    {
        if (!FS::ensureFilePathExists(filename))
        {
            return false;
        }
        std::ostringstream s;
        nbt::io::write_tag("", *levelInfo, s);
        const std::string data = s.str();
        QByteArray val(data.data(), static_cast<qsizetype>(data.size()));
        FS::write(filename, val);
        return true;
    }
    catch (...)
    {
        return false;
    }
}

static QString stripMinecraftFormatting(const QString& str)
{
    QString result;
    int i = 0;
    while (i < str.size())
    {
        if (str[i] == QChar(0xA7) && i + 1 < str.size())
        {
            i += 2;
        }
        else
        {
            result.append(str[i]);
            ++i;
        }
    }
    return result;
}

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
    void done(bool success, int currentPlayers, int maxPlayers, int pingMs,
              const QString& motd, const QByteArray& icon);

private:
    void finish(bool success, int currentPlayers = 0, int maxPlayers = 0,
                int pingMs = 0, const QString& motd = {},
                const QByteArray& icon = {})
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
        Q_EMIT done(success, currentPlayers, maxPlayers, pingMs, motd, icon);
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

        QByteArray statusReq;
        writeVarInt(statusReq, 0x00);
        m_socket->write(framePacket(statusReq));

        m_state = WaitingStatusResponse;
    }

    void onReadyRead()
    {
        if (m_finished)
        {
            return;
        }
        constexpr qint64 maxBufferSize = MAX_STATUS_PACKET_SIZE + 5;
        const qint64 remaining = maxBufferSize - m_buffer.size();
        if (remaining <= 0)
        {
            finish(false);
            return;
        }
        m_buffer.append(m_socket->read(remaining));
        tryParsePackets();
        if (!m_finished && m_socket->bytesAvailable() > 0 &&
            m_buffer.size() >= maxBufferSize)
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
            auto srv = m_dns->serviceRecords().first();
            m_connectHost = srv.target();
            if (m_connectHost.endsWith(u'.'))
            {
                m_connectHost.chop(1);
            }
            m_port = srv.port();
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

    static void writeVarInt(QByteArray& buf, int value)
    {
        do
        {
            quint8 temp = static_cast<quint8>(value & 0x7F);
            value = static_cast<int>(static_cast<unsigned int>(value) >> 7);
            if (value != 0)
            {
                temp |= 0x80;
            }
            buf.append(static_cast<char>(temp));
        } while (value != 0);
    }

    static void writeString(QByteArray& buf, const QString& str)
    {
        QByteArray utf8 = str.toUtf8();
        writeVarInt(buf, utf8.size());
        buf.append(utf8);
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
            quint8 b = static_cast<quint8>(m_buffer.at(pos++));
            value |= static_cast<quint32>(b & 0x7F) << shift;
            shift += 7;
            if (!(b & 0x80))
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
            int packetLen;
            if (!tryReadVarInt(pos, packetLen))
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
            if (packetLen <= 0 || packetLen > MAX_STATUS_PACKET_SIZE)
            {
                finish(false);
                return;
            }
            if (m_buffer.size() - pos < packetLen)
            {
                return;
            }

            int packetEnd = pos + packetLen;
            do
            {
                int packetId;
                if (!tryReadVarInt(pos, packetId))
                {
                    break;
                }

                if (m_state == WaitingStatusResponse && packetId == 0x00)
                {
                    int jsonLen;
                    if (!tryReadVarInt(pos, jsonLen) || jsonLen <= 0 ||
                        jsonLen > MAX_STATUS_PACKET_SIZE ||
                        pos + jsonLen > packetEnd)
                    {
                        break;
                    }
                    QJsonParseError parseError;
                    QJsonDocument doc = QJsonDocument::fromJson(
                        QByteArray::fromRawData(m_buffer.constData() + pos,
                                                jsonLen),
                        &parseError);
                    if (parseError.error != QJsonParseError::NoError ||
                        !doc.isObject())
                    {
                        finish(false);
                        return;
                    }
                    QJsonObject root = doc.object();

                    QJsonValue desc = root[u"description"_s];
                    if (desc.isObject())
                    {
                        m_motd = desc.toObject()[u"text"_s].toString();
                    }
                    else if (desc.isString())
                    {
                        m_motd = desc.toString();
                    }

                    QJsonObject players = root[u"players"_s].toObject();
                    m_currentPlayers = players[u"online"_s].toInt();
                    m_maxPlayers = players[u"max"_s].toInt();

                    QString favicon = root[u"favicon"_s].toString();
                    if (favicon.startsWith(u"data:image/png;base64,"_s))
                    {
                        QByteArray decoded =
                            QByteArray::fromBase64(favicon.mid(22).toLatin1());
                        if (decoded.size() <= MAX_FAVICON_SIZE)
                        {
                            QBuffer faviconBuf(&decoded);
                            faviconBuf.open(QIODevice::ReadOnly);
                            QImageReader reader(&faviconBuf, "PNG");
                            QSize dims = reader.size();
                            if (dims.isValid() && dims.width() <= 64 &&
                                dims.height() <= 64 && reader.canRead())
                            {
                                m_icon = decoded;
                            }
                        }
                    }

                    QByteArray pingPayload;
                    writeVarInt(pingPayload, 0x01);
                    qint64 ts = QDateTime::currentMSecsSinceEpoch();
                    for (int i = 7; i >= 0; i--)
                    {
                        pingPayload.append(
                            static_cast<char>((ts >> (i * 8)) & 0xFF));
                    }
                    m_socket->write(framePacket(pingPayload));
                    m_pingTimer.start();
                    m_state = WaitingPong;
                }
                else if (m_state == WaitingPong && packetId == 0x01)
                {
                    int pingMs = static_cast<int>(m_pingTimer.elapsed());
                    finish(true, m_currentPlayers, m_maxPlayers, pingMs, m_motd,
                           m_icon);
                    return;
                }
            } while (0);

            m_buffer.remove(0, packetEnd);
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
        connect(m_watcher, &QFileSystemWatcher::fileChanged, this,
                &ServersModel::fileChanged);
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
    virtual ~ServersModel() {};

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

    int addEmptyRow(int position)
    {
        if (m_locked)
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
        if (m_locked)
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
        if (m_locked)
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
        if (m_locked)
        {
            return false;
        }
        int count = rowCount();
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
        if (section < 0 || section >= COLUMN_COUNT)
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

        int row = index.row();
        int column = index.column();
        if (column < 0 || column >= COLUMN_COUNT)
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
                        return APPLICATION->getThemedIcon(u"unknown_server"_s);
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
                        if (!m_servers[row].m_checked || !m_servers[row].m_up)
                        {
                            return QVariant();
                        }
                        if (m_servers[row].m_currentPlayers == 0)
                        {
                            return QColor(Qt::gray);
                        }
                        if (m_servers[row].m_currentPlayers >=
                            m_servers[row].m_maxPlayers)
                        {
                            return QColor(Qt::red);
                        }
                        return QColor(Qt::green);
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
                        int ping = m_servers[row].m_ping;
                        if (ping < 80)
                        {
                            return QColor(Qt::green);
                        }
                        if (ping < 150)
                        {
                            return QColor(Qt::yellow);
                        }
                        if (ping < 200)
                        {
                            return QColor(255, 165, 0);  // orange
                        }
                        return QColor(Qt::red);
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
        return COLUMN_COUNT;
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
        if (m_locked)
        {
            return;
        }
        auto server = at(row);
        if (!server || server->m_name == name)
        {
            return;
        }
        server->m_name = name;
        Q_EMIT dataChanged(index(row, 0), index(row, COLUMN_COUNT - 1));
        scheduleSave();
    }

    void setAddress(int row, const QString& address)
    {
        if (m_locked)
        {
            return;
        }
        auto server = at(row);
        if (!server || server->m_address == address)
        {
            return;
        }
        server->m_address = address;
        Q_EMIT dataChanged(index(row, 0), index(row, COLUMN_COUNT - 1));
        scheduleSave();
    }

    void setAcceptsTextures(int row, Server::AcceptsTextures textures)
    {
        if (m_locked)
        {
            return;
        }
        auto server = at(row);
        if (!server || server->m_acceptsTextures == textures)
        {
            return;
        }
        server->m_acceptsTextures = textures;
        Q_EMIT dataChanged(index(row, 0), index(row, COLUMN_COUNT - 1));
        scheduleSave();
    }

    void load()
    {
        cancelSave();
        beginResetModel();
        QList<Server> servers;
        auto serversDat = parseServersDat(serversPath());
        do
        {
            if (!serversDat ||
                !serversDat->has_key("servers", nbt::tag_type::List))
            {
                break;
            }
            auto& serversList = serversDat->at("servers").as<nbt::tag_list>();
            if (serversList.el_type() != nbt::tag_type::Compound)
            {
                break;
            }
            for (auto iter = serversList.begin(); iter != serversList.end();
                 iter++)
            {
                auto& serverTag = (*iter).as<nbt::tag_compound>();
                Server s(serverTag);
                servers.append(s);
            }
        } while (0);
        m_servers.swap(servers);
        m_loaded = true;
        endResetModel();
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

        QPersistentModelIndex persistentIdx(index(row, 0));
        quint64 generation = ++m_servers[row].m_pingGeneration;

        m_servers[row].m_checked = false;
        m_servers[row].m_up = false;
        Q_EMIT dataChanged(index(row, 0), index(row, COLUMN_COUNT - 1));

        QString addr = m_servers[row].m_address.trimmed();
        if (addr.isEmpty())
        {
            return;
        }

        auto target = MinecraftServerTarget::parse(addr);

        auto* pinger = new ServerPinger(target.address, target.port, this);
        m_pendingPings.insert(pinger, PendingPing{persistentIdx, generation});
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
        qCDebug(lcLauncher) << "Changed:" << path;
        load();
    }
    void fileChanged(const QString& path)
    {
        qCDebug(lcLauncher) << "Changed:" << path;
    }

private Q_SLOTS:
    void save_internal()
    {
        cancelSave();
        QString path = serversPath();
        qCDebug(lcLauncher) << "Server list about to be saved to" << path;

        nbt::tag_compound out;
        nbt::tag_list list;
        for (auto& server : m_servers)
        {
            nbt::tag_compound serverNbt;
            server.serialize(serverNbt);
            list.push_back(std::move(serverNbt));
        }
        out.insert("servers", nbt::value(std::move(list)));

        if (!serializeServerDat(path, &out))
        {
            qCDebug(lcLauncher) << "Failed to save server list:" << path
                     << "Will try again.";
            scheduleSave();
        }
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
        int r = pending.target.row();
        if (m_servers[r].m_pingGeneration != pending.generation)
        {
            return;
        }
        m_servers[r].m_checked = true;
        m_servers[r].m_up = success;
        m_servers[r].m_currentPlayers = current;
        m_servers[r].m_maxPlayers = max;
        m_servers[r].m_ping = ping;
        m_servers[r].m_motd = motd;
        if (!icon.isEmpty() && icon != m_servers[r].m_icon)
        {
            m_servers[r].setIconBytes(icon);
            // While the game runs it owns servers.dat, writing our
            // copy then could undo its changes
            if (!m_locked)
            {
                scheduleSave();
            }
        }
        Q_EMIT dataChanged(index(r, 0), index(r, COLUMN_COUNT - 1));
    }

    void onPingerDestroyed(QObject* obj)
    {
        m_pendingPings.remove(obj);
    }

    void updateFSObserver()
    {
        bool observingFS = m_watcher->directories().contains(m_path);
        if (m_observed && m_locked)
        {
            if (!observingFS)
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
            if (observingFS)
            {
                qCWarning(lcLauncher) << "Will stop watching" << m_path;
                if (!m_watcher->removePath(m_path))
                {
                    qCWarning(lcLauncher) << "Failed to stop watching" << m_path;
                }
            }
        }
    }

    QString serversPath()
    {
        QFileInfo foo(FS::pathCombine(m_path, u"servers.dat"_s));
        return foo.filePath();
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
    QString m_path;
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
            auto idx = m_pingQueue.dequeue();
            if (idx.isValid())
            {
                pingServer(idx.row());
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

ServersPage::ServersPage(InstancePtr inst, QWidget* parent)
    : QMainWindow(parent), ui(new Ui::ServersPage)
{
    ui->setupUi(this);
    m_inst = inst;
    m_model = new ServersModel(inst->gameRoot(), this);
    ui->serversView->setIconSize(QSize(64, 64));
    ui->serversView->setModel(m_model);
    ui->serversView->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(ui->serversView, &QTreeView::customContextMenuRequested, this,
            &ServersPage::ShowContextMenu);

    auto head = ui->serversView->header();
    if (head->count())
    {
        head->setSectionResizeMode(0, QHeaderView::Stretch);
        for (int i = 1; i < head->count(); i++)
        {
            head->setSectionResizeMode(i, QHeaderView::ResizeToContents);
        }
    }

    auto selectionModel = ui->serversView->selectionModel();
    connect(selectionModel, &QItemSelectionModel::currentChanged, this,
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
            &ServersPage::rowsRemoved);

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
    delete ui;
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
    QMenu* filteredMenu = QMainWindow::createPopupMenu();
    filteredMenu->removeAction(ui->toolBar->toggleViewAction());
    return filteredMenu;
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

void ServersPage::currentChanged(const QModelIndex& current,
                                 const QModelIndex& /*previous*/)
{
    int nextServer = -1;
    if (!current.isValid())
    {
        nextServer = -1;
    }
    else
    {
        nextServer = current.row();
    }
    currentServer = nextServer;
    updateState();
}

// WARNING: this is here because currentChanged is not accurate when removing
// rows. the current item needs to be fixed up after removal.
void ServersPage::rowsRemoved(const QModelIndex& /*parent*/, int first,
                              int last)
{
    if (currentServer < first)
    {
        // current was before the removal
        return;
    }
    else if (currentServer >= first && currentServer <= last)
    {
        // current got removed...
        return;
    }
    else
    {
        // current was past the removal
        int count = last - first + 1;
        currentServer -= count;
    }
}

void ServersPage::nameEdited(const QString& name)
{
    m_model->setName(currentServer, name);
}

void ServersPage::addressEdited(const QString& address)
{
    m_model->setAddress(currentServer, address);
    if (!address.trimmed().isEmpty())
    {
        m_pingDebounceTarget = m_model->index(currentServer, 0);
        m_pingDebounce.start();
    }
}

void ServersPage::resourceIndexChanged(int index)
{
    auto acceptsTextures = Server::AcceptsTextures(index);
    m_model->setAcceptsTextures(currentServer, acceptsTextures);
}

void ServersPage::updateState()
{
    auto server = m_model->at(currentServer);

    bool serverEditEnabled = server && !m_locked;
    ui->addressLine->setEnabled(serverEditEnabled);
    ui->nameLine->setEnabled(serverEditEnabled);
    ui->resourceComboBox->setEnabled(serverEditEnabled);
    ui->actionMove_Down->setEnabled(serverEditEnabled);
    ui->actionMove_Up->setEnabled(serverEditEnabled);
    ui->actionRemove->setEnabled(serverEditEnabled);
    ui->actionJoin->setEnabled(serverEditEnabled);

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

    ui->actionAdd->setDisabled(m_locked);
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

void ServersPage::on_actionAdd_triggered()
{
    int position = m_model->addEmptyRow(currentServer + 1);
    if (position < 0)
    {
        return;
    }
    // select the new row
    ui->serversView->selectionModel()->setCurrentIndex(
        m_model->index(position), QItemSelectionModel::SelectCurrent |
                                      QItemSelectionModel::Clear |
                                      QItemSelectionModel::Rows);
    currentServer = position;
}

void ServersPage::on_actionRemove_triggered()
{
    m_model->removeRow(currentServer);
}

void ServersPage::on_actionMove_Up_triggered()
{
    if (m_model->moveUp(currentServer))
    {
        currentServer--;
    }
}

void ServersPage::on_actionMove_Down_triggered()
{
    if (m_model->moveDown(currentServer))
    {
        currentServer++;
    }
}

void ServersPage::on_actionJoin_triggered()
{
    auto* server = m_model->at(currentServer);
    if (!server)
    {
        return;
    }
    const auto& address = server->m_address;
    APPLICATION->launch(m_inst, true, false, nullptr,
                        std::make_shared<MinecraftServerTarget>(
                            MinecraftServerTarget::parse(address)));
}

void ServersPage::on_actionRefresh_triggered()
{
    m_model->pingAll();
}

#include "ServersPage.moc"

#include "moc_ServersPage.cpp"
