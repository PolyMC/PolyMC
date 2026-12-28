// SPDX-License-Identifier: GPL-3.0-only

#include "ModpackShareTask.h"

#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QPromise>
#include <QRandomGenerator>
#include <QThread>
#include <QtConcurrentRun>
#include <QtEndian>

#include "Iroh.h"
#include "Logging.h"

using namespace Qt::StringLiterals;

// The guest opens a stream and sends the secret. The host answers with
//   - the size of the pack, 64 bit big endian
//   - the length of its file name, 16 bit big endian
//   - the file name in UTF-8
//   - the pack
// or with nothing if the secret is wrong, or with a size of UINT64_MAX and a
// name length of 0 if it is already serving as many guests as it can. iroh
// encrypts and authenticates all of it. Change the version at the end if you
// change any of this.
static const QByteArray ALPN = "polymc/modpack-share/0";

static constexpr int SECRET_SIZE = 16;
static constexpr int HEADER_SIZE = sizeof(quint64) + sizeof(quint16);
static constexpr qint64 CHUNK_SIZE = 64 * 1024;
static constexpr int MAX_GUESTS = 8;
static constexpr int MAX_GUEST_THREADS = 2 * MAX_GUESTS;
static constexpr quint64 BUSY_SIZE = UINT64_MAX;
static constexpr int ONLINE_TIMEOUT_MS = 10000;
static constexpr int ONLINE_POLL_MS = 500;
static constexpr int SPEED_UPDATE_MS = 500;
static constexpr int SPEED_WINDOW_MS = 3000;

ModpackShareIdentity ModpackShareIdentity::generate()
{
    ModpackShareIdentity identity;
    identity.key = Iroh::generateKey();
    identity.secret.resize(SECRET_SIZE);
    QRandomGenerator::system()->generate(identity.secret.begin(),
                                         identity.secret.end());
    return identity;
}

bool ModpackShareIdentity::isValid() const
{
    return !key.isEmpty() && secret.size() == SECRET_SIZE;
}

// A share code is SHARE_CODE_PREFIX, the ticket of the host without iroh's own
// prefix, and the secret in base32 like the rest of the ticket
static const QByteArray SHARE_CODE_PREFIX = "polymc";
static const QByteArray TICKET_PREFIX = "endpoint";
static const QByteArray BASE32_ALPHABET = "abcdefghijklmnopqrstuvwxyz234567";
static constexpr int SECRET_BASE32_SIZE = (SECRET_SIZE * 8 + 4) / 5;

static QByteArray toBase32(const QByteArray& data)
{
    QByteArray text;
    quint32 buffer = 0;
    int bits = 0;
    for (const char byte : data)
    {
        buffer = (buffer << 8) | static_cast<quint8>(byte);
        bits += 8;
        while (bits >= 5)
        {
            bits -= 5;
            text += BASE32_ALPHABET[(buffer >> bits) & 31];
        }
    }
    if (bits > 0)
    {
        text += BASE32_ALPHABET[(buffer << (5 - bits)) & 31];
    }
    return text;
}

// Returns nothing if the text isn't what toBase32() would create
static QByteArray fromBase32(const QByteArray& text)
{
    QByteArray data;
    quint32 buffer = 0;
    int bits = 0;
    for (const char character : text)
    {
        const auto value = BASE32_ALPHABET.indexOf(character);
        if (value < 0)
        {
            return {};
        }
        buffer = (buffer << 5) | static_cast<quint32>(value);
        bits += 5;
        if (bits >= 8)
        {
            bits -= 8;
            data += static_cast<char>((buffer >> bits) & 0xff);
        }
    }
    return toBase32(data) == text ? data : QByteArray();
}

static QString createShareCode(const QByteArray& ticket,
                               const QByteArray& secret)
{
    Q_ASSERT(ticket.startsWith(TICKET_PREFIX));
    return QString::fromLatin1(SHARE_CODE_PREFIX +
                               ticket.mid(TICKET_PREFIX.size()) +
                               toBase32(secret));
}

static bool parseShareCode(const QString& text, Iroh::Address& address,
                           QByteArray& secret)
{
    const QByteArray code = text.trimmed().toLatin1();
    if (code.startsWith(SHARE_CODE_PREFIX) &&
        code.size() > SHARE_CODE_PREFIX.size() + SECRET_BASE32_SIZE)
    {
        secret = fromBase32(code.right(SECRET_BASE32_SIZE));
        return secret.size() == SECRET_SIZE &&
               address.parse(TICKET_PREFIX +
                             code.chopped(SECRET_BASE32_SIZE)
                                 .mid(SHARE_CODE_PREFIX.size()));
    }

    // Codes used to be the unchanged ticket and the secret in hex
    const QByteArray hex = code.right(SECRET_SIZE * 2);
    secret = QByteArray::fromHex(hex);
    return secret.toHex() == hex && secret.size() == SECRET_SIZE &&
           address.parse(code.chopped(SECRET_SIZE * 2));
}

bool isModpackShareCode(const QString& text)
{
    Iroh::Address address;
    QByteArray secret;
    return parseShareCode(text, address, secret);
}

ModpackShareTask::ModpackShareTask(QString pack_path,
                                   ModpackShareIdentity identity,
                                   Iroh::Network network, QObject* parent)
    : Task(parent),
      m_pack_path(std::move(pack_path)),
      m_identity(std::move(identity)),
      m_network(network),
      m_download_slots(MAX_GUESTS)
{
    setAbortable(true);
    m_pool.setMaxThreadCount(2);
    // Extra threads so turned-away guests can still be answered promptly
    m_guest_pool.setMaxThreadCount(MAX_GUEST_THREADS);
    connect(&m_watcher, &QFutureWatcherBase::finished, this,
            &ModpackShareTask::onShareFinished);
    connect(this, &ModpackShareTask::codeCreated, this,
            &ModpackShareTask::onCodeCreated, Qt::QueuedConnection);
    connect(this, &ModpackShareTask::downloadStarted, this,
            &ModpackShareTask::onDownloadStarted, Qt::QueuedConnection);
    connect(this, &ModpackShareTask::downloadFinished, this,
            &ModpackShareTask::onDownloadFinished, Qt::QueuedConnection);
}

ModpackShareTask::~ModpackShareTask()
{
    abort();
    // The workers use our members
    m_pool.waitForDone();
}

bool ModpackShareTask::abort()
{
    if (isRunning() && !m_aborted.exchange(true))
    {
        setStatus(tr("Aborting..."));
        (void)QtConcurrent::run(&m_pool, &ModpackShareTask::interruptAccept,
                                this);
    }
    return true;
}

void ModpackShareTask::executeTask()
{
    m_aborted = false;
    m_active = 0;
    m_completed = 0;

    setStatus(tr("Connecting..."));
    setProgress(0, 0);
    m_watcher.setFuture(
        QtConcurrent::run(&m_pool, &ModpackShareTask::share, this));
}

Result<> ModpackShareTask::share()
{
    if (!QFileInfo(m_pack_path).isReadable())
    {
        return Unexpected(tr("Can't read %1").arg(m_pack_path));
    }

    auto endpoint = std::make_unique<Iroh::Endpoint>();
    if (!endpoint->bind(m_network, ALPN, m_identity.key))
    {
        return Unexpected(tr("Can't open a network connection."));
    }

    if (m_network == Iroh::Network::Internet)
    {
        bool online = false;
        for (int waited = 0; !online && waited < ONLINE_TIMEOUT_MS;
             waited += ONLINE_POLL_MS)
        {
            if (m_aborted)
            {
                return {};
            }
            online = endpoint->waitOnline(ONLINE_POLL_MS);
        }
        if (!online)
        {
            qCWarning(lcNet)
                << "No iroh relay is reachable, the instance may only be "
                   "available in the local network";
        }
    }

    Iroh::Address address;
    if (!endpoint->address(address))
    {
        return Unexpected(tr("Can't find out the address of this computer."));
    }
    // Loopback addresses can't be looked up
    const auto ticket = m_network == Iroh::Network::Internet
                            ? address.toPermanentTicket()
                            : address.toTicket();
    // The host's identity isn't secret: iroh's servers know it as well
    const QString code = createShareCode(ticket, m_identity.secret);

    {
        QMutexLocker lock(&m_endpoint_mutex);
        m_endpoint = std::move(endpoint);
    }
    Q_EMIT codeCreated(code, QPrivateSignal());

    serveGuests();

    {
        QMutexLocker lock(&m_endpoint_mutex);
        endpoint = std::move(m_endpoint);
    }
    // Closes the connections, so guests that are still downloading stop
    endpoint.reset();
    m_guest_pool.waitForDone();
    return {};
}

void ModpackShareTask::serveGuests()
{
    while (!m_aborted)
    {
        Iroh::Connection connection;
        if (!m_endpoint->accept(connection))
        {
            // Usually the fault of whoever tried to connect
            QThread::msleep(100);
            continue;
        }
        if (m_aborted)
        {
            return;
        }

        (void)QtConcurrent::run(&m_guest_pool, &ModpackShareTask::serveGuest,
                                this, connection.release());
    }
}

static bool sendPack(Iroh::Connection connection, Iroh::SendStream send,
                     QFile& pack, const QString& pack_path,
                     const std::atomic_bool& aborted)
{
    const QByteArray name =
        QFileInfo(pack_path).fileName().toUtf8().left(UINT16_MAX);
    QByteArray header(HEADER_SIZE, Qt::Uninitialized);
    qToBigEndian<quint64>(pack.size(), header.data());
    qToBigEndian<quint16>(name.size(), header.data() + sizeof(quint64));
    if (!Iroh::write(send, header + name))
    {
        return false;
    }

    qint64 remaining = pack.size();
    while (remaining > 0)
    {
        const auto chunk = pack.read(qMin(CHUNK_SIZE, remaining));
        if (aborted || chunk.isEmpty() || !Iroh::write(send, chunk))
        {
            return false;
        }
        remaining -= chunk.size();
    }
    pack.close();
    if (send_stream_finish(send.release()) != ENDPOINT_RESULT_OK)
    {
        return false;
    }

    // Closing it ourselves would drop the data that is still on the way
    return connection_closed(connection.release()) == ENDPOINT_RESULT_OK &&
           !aborted;
}

void ModpackShareTask::serveGuest(struct Connection* raw_connection)
{
    Iroh::Connection connection(raw_connection);
    Iroh::SendStream send;
    Iroh::RecvStream recv;
    if (connection_accept_bi(connection.ref(), send.ref(), recv.ref()) !=
        ENDPOINT_RESULT_OK)
    {
        return;
    }

    QFile pack(m_pack_path);
    const bool allowed =
        Iroh::readExactly(recv, SECRET_SIZE, m_aborted) == m_identity.secret;
    if (!allowed || !pack.open(QIODevice::ReadOnly))
    {
        qCWarning(lcNet) << "Refused to send the instance:"
                         << (allowed ? pack.errorString()
                                     : u"wrong share code"_s);
        // The guest closes the connection once it gets the empty answer
        send_stream_finish(send.release());
        connection_closed(connection.release());
        return;
    }

    if (!m_download_slots.tryAcquire())
    {
        qCWarning(lcNet) << "Refused to send the instance: too many downloads";
        pack.close();
        QByteArray header(HEADER_SIZE, Qt::Uninitialized);
        qToBigEndian<quint64>(BUSY_SIZE, header.data());
        qToBigEndian<quint16>(0, header.data() + sizeof(quint64));
        if (Iroh::write(send, header) &&
            send_stream_finish(send.release()) == ENDPOINT_RESULT_OK)
        {
            connection_closed(connection.release());
        }
        return;
    }

    bool completed = false;
    {
        // Keep the slot until the guest has closed the connection, and release
        // it before emitting downloadFinished so a waiting retry can connect
        const QSemaphoreReleaser slot(m_download_slots);
        Q_EMIT downloadStarted(QPrivateSignal());
        completed = sendPack(std::move(connection), std::move(send), pack,
                             m_pack_path, m_aborted);
    }
    Q_EMIT downloadFinished(completed, QPrivateSignal());
}

// iroh's C API can't cancel waiting for a guest, so connect as one
void ModpackShareTask::interruptAccept()
{
    Iroh::Endpoint guest;
    bool bound = false;
    while (true)
    {
        Iroh::Address address;
        {
            QMutexLocker lock(&m_endpoint_mutex);
            // Not waiting for guests yet, and won't after seeing m_aborted
            if (!m_endpoint)
            {
                return;
            }
            m_endpoint->address(address);
        }
        // The other addresses may be unreachable from here
        address.addLoopback();

        bound = bound || guest.bind(m_network, ALPN);
        Iroh::Connection connection;
        if (bound && guest.connect(address, connection))
        {
            return;
        }
        QThread::msleep(100);
    }
}

void ModpackShareTask::onCodeCreated(const QString& code)
{
    if (!m_aborted)
    {
        setStatus(tr("Sharing the instance..."));
        Q_EMIT shareCodeReady(code);
    }
}

void ModpackShareTask::onDownloadStarted()
{
    m_active++;
    Q_EMIT downloadsChanged(m_active, m_completed);
}

void ModpackShareTask::onDownloadFinished(bool completed)
{
    m_active--;
    if (completed)
    {
        m_completed++;
    }
    Q_EMIT downloadsChanged(m_active, m_completed);
}

void ModpackShareTask::onShareFinished()
{
    const auto result = m_watcher.result();
    if (m_aborted || result)
    {
        emitAborted();
        return;
    }
    emitFailed(result.error());
}

// Doesn't use the task, which may be gone before this notices that it was
// cancelled
static Result<QString> receivePack(QPromise<Result<QString>>& promise,
                                   const QString& share_code,
                                   const QString& output_path,
                                   Iroh::Network network,
                                   const std::atomic_bool& cancelled)
{
    QByteArray secret;
    Iroh::Address address;
    if (!parseShareCode(share_code, address, secret))
    {
        return Unexpected(
            ModpackReceiveTask::tr("This isn't a valid share code."));
    }

    Iroh::Endpoint endpoint;
    if (!endpoint.bind(network, ALPN))
    {
        return Unexpected(
            ModpackReceiveTask::tr("Can't open a network connection."));
    }

    Iroh::Connection connection;
    Iroh::SendStream send;
    Iroh::RecvStream recv;
    if (cancelled)
    {
        return {};
    }
    if (!endpoint.connect(address, connection) ||
        connection_open_bi(connection.ref(), send.ref(), recv.ref()) !=
            ENDPOINT_RESULT_OK ||
        !Iroh::write(send, secret) ||
        send_stream_finish(send.release()) != ENDPOINT_RESULT_OK)
    {
        return Unexpected(ModpackReceiveTask::tr(
            "Can't connect to the other computer. The instance is only "
            "available while it is being shared."));
    }

    const auto header = Iroh::readExactly(recv, HEADER_SIZE, cancelled);
    if (header.size() != HEADER_SIZE)
    {
        return Unexpected(
            ModpackReceiveTask::tr("The other computer refused to send the "
                                   "instance."));
    }
    const auto size = qFromBigEndian<quint64>(header.constData());
    if (size == BUSY_SIZE)
    {
        return Unexpected(ModpackReceiveTask::tr(
            "The other computer is already sending the instance to as many "
            "people as it can. Try again later."));
    }
    const auto name_size =
        qFromBigEndian<quint16>(header.constData() + sizeof(quint64));
    const auto raw_name = Iroh::readExactly(recv, name_size, cancelled);
    if (raw_name.size() != name_size)
    {
        return Unexpected(ModpackReceiveTask::tr("The connection was lost."));
    }
    const auto pack_name = QString::fromUtf8(raw_name);

    // In KiB, because this only takes an int
    promise.setProgressRange(
        0, static_cast<int>(qBound<quint64>(1, size / 1024, INT_MAX)));

    const QString part_path = output_path + u".part"_s;
    QFile part(part_path);
    if (!part.open(QIODevice::WriteOnly))
    {
        return Unexpected(ModpackReceiveTask::tr("Can't write %1: %2")
                              .arg(part_path, part.errorString()));
    }

    quint64 received = 0;
    while (received < size)
    {
        const auto chunk = Iroh::read(
            recv,
            static_cast<qint64>(qMin<quint64>(CHUNK_SIZE, size - received)),
            cancelled);
        if (chunk.isEmpty())
        {
            part.remove();
            return Unexpected(
                ModpackReceiveTask::tr("The connection was lost."));
        }
        if (part.write(chunk) != chunk.size())
        {
            const QString error = part.errorString();
            part.remove();
            return Unexpected(ModpackReceiveTask::tr("Can't write %1: %2")
                                  .arg(part_path, error));
        }
        received += chunk.size();
        promise.setProgressValue(
            static_cast<int>(qMin<quint64>(received / 1024, INT_MAX)));
    }

    // Tells the host that everything arrived
    connection_close(connection.release());

    if (cancelled)
    {
        part.remove();
        return {};
    }
    // Closing it can fail as well, if the disk is full
    const bool written = part.flush();
    part.close();
    if (!written ||
        (QFile::exists(output_path) && !QFile::remove(output_path)) ||
        !part.rename(output_path))
    {
        const QString error = part.errorString();
        part.remove();
        return Unexpected(ModpackReceiveTask::tr("Can't write %1: %2")
                              .arg(output_path, error));
    }
    return pack_name;
}

static void runReceivePack(QPromise<Result<QString>>& promise,
                           const QString& share_code,
                           const QString& output_path, Iroh::Network network,
                           const std::shared_ptr<std::atomic_bool>& cancelled)
{
    promise.addResult(
        receivePack(promise, share_code, output_path, network, *cancelled));
}

ModpackReceiveTask::ModpackReceiveTask(QString share_code, QString output_path,
                                       Iroh::Network network, QObject* parent)
    : Task(parent),
      m_share_code(std::move(share_code)),
      m_output_path(std::move(output_path)),
      m_network(network)
{
    setAbortable(true);
    connect(&m_watcher, &QFutureWatcherBase::finished, this,
            &ModpackReceiveTask::onFinished);
    connect(&m_watcher, &QFutureWatcherBase::progressRangeChanged, this,
            &ModpackReceiveTask::onProgress);
    connect(&m_watcher, &QFutureWatcherBase::progressValueChanged, this,
            &ModpackReceiveTask::onProgress);
    // Not updated with the progress, so that it also notices when nothing
    // arrives any more
    m_speed_timer.setInterval(SPEED_UPDATE_MS);
    connect(&m_speed_timer, &QTimer::timeout, this,
            &ModpackReceiveTask::updateDetails);
}

ModpackReceiveTask::~ModpackReceiveTask()
{
    if (m_cancelled)
    {
        *m_cancelled = true;
    }
    m_watcher.cancel();
}

bool ModpackReceiveTask::abort()
{
    if (isRunning())
    {
        // Connecting can't be interrupted, so don't wait for it
        *m_cancelled = true;
        m_watcher.cancel();
        m_speed_timer.stop();
        emitAborted();
    }
    return true;
}

void ModpackReceiveTask::executeTask()
{
    setStatus(tr("Connecting to the other computer..."));
    setProgress(0, 0);
    m_cancelled = std::make_shared<std::atomic_bool>(false);
    m_watcher.setFuture(QtConcurrent::run(
        &runReceivePack, m_share_code, m_output_path, m_network, m_cancelled));
}

void ModpackReceiveTask::onProgress()
{
    // There is no range until the host has answered
    if (!isRunning() || m_watcher.progressMaximum() <= 0)
    {
        return;
    }
    setProgress(qint64(m_watcher.progressValue()) * 1024,
                qint64(m_watcher.progressMaximum()) * 1024);
    if (!m_speed_timer.isActive())
    {
        setStatus(tr("Downloading the instance..."));
        m_download_time.start();
        m_speed_timer.start();
        updateDetails();
    }
}

void ModpackReceiveTask::updateDetails()
{
    const qint64 now = m_download_time.elapsed();
    m_samples.append({now, getProgress()});
    while (m_samples.size() > 2 &&
           now - m_samples.first().time > SPEED_WINDOW_MS)
    {
        m_samples.removeFirst();
    }

    const QLocale locale;
    const QString progress =
        tr("%1 / %2", "downloaded / total size")
            .arg(locale.formattedDataSize(getProgress()),
                 locale.formattedDataSize(getTotalProgress()));
    const qint64 time = now - m_samples.first().time;
    if (time <= 0)
    {
        Q_EMIT details(progress);
        return;
    }
    const qint64 speed =
        (getProgress() - m_samples.first().received) * 1000 / time;
    Q_EMIT details(tr("%1 (%2/s)", "progress (speed per second)")
                       .arg(progress, locale.formattedDataSize(speed)));
}

void ModpackReceiveTask::onFinished()
{
    m_speed_timer.stop();
    if (!isRunning() || m_watcher.isCanceled())
    {
        return;
    }
    Q_EMIT details({});
    const auto result = m_watcher.result();
    if (!result)
    {
        emitFailed(result.error());
        return;
    }
    m_pack_name = result.value();
    emitSucceeded();
}
