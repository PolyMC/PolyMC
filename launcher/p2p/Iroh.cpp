// SPDX-License-Identifier: GPL-3.0-only

#include "Iroh.h"

#include <QSet>

namespace Iroh
{

namespace
{
constexpr uint64_t WRITE_TIMEOUT_MS = 60000;
constexpr uint64_t READ_TIMEOUT_MS = 30000;
// How long it takes to notice that a read was cancelled
constexpr uint64_t READ_POLL_MS = 250;

slice_ref_uint8_t toSlice(const QByteArray& data)
{
    const void* bytes = data.constData();
    return {static_cast<const uint8_t*>(bytes),
            static_cast<size_t>(data.size())};
}

QByteArray takeString(char* string)
{
    QByteArray result(string);
    rust_free_string(string);
    return result;
}
}  // namespace

bool Address::parse(const QByteArray& ticket)
{
    // Overwrites the address without freeing it, but an empty one owns nothing
    endpoint_addr_free(release());
    return endpoint_addr_from_string(ticket.constData(), &m_addr) ==
           ADDR_RESULT_OK;
}

QByteArray Address::toTicket() const
{
    return takeString(endpoint_addr_as_str(&m_addr));
}

QByteArray Address::toPermanentTicket() const
{
    EndpointAddr_t id_only = endpoint_addr_new(m_addr.id);
    const auto ticket = takeString(endpoint_addr_as_str(&id_only));
    endpoint_addr_free(id_only);
    return ticket;
}

void Address::addLoopback()
{
    QSet<QByteArray> loopback;
    for (size_t i = 0; i < m_addr.ip_addrs.len; i++)
    {
        const QByteArray address = takeString(
            socket_addr_as_str(endpoint_addr_ip_addrs_nth(&m_addr, i)));
        const QByteArray port = address.mid(address.lastIndexOf(':'));
        loopback.insert((address.startsWith('[') ? "[::1]" : "127.0.0.1") +
                        port);
    }
    for (const auto& address : loopback)
    {
        SocketAddr_t* parsed = socket_addr_default();
        if (socket_addr_from_string(address.constData(), &parsed) ==
            ADDR_RESULT_OK)
        {
            endpoint_addr_add_ip_addrs(&m_addr, parsed);
        }
        else
        {
            socket_addr_free(parsed);
        }
    }
}

Endpoint::~Endpoint()
{
    if (m_ptr)
    {
        endpoint_close(m_ptr);
    }
}

bool Endpoint::bind(Network network, const QByteArray& alpn,
                    const QByteArray& key)
{
    m_alpn = alpn;

    EndpointConfig_t config = endpoint_config_default();
    endpoint_config_add_alpn(&config, toSlice(m_alpn));
    if (!key.isEmpty())
    {
        SecretKey_t* secret_key = secret_key_default();
        if (secret_key_from_base32(key.constData(), &secret_key) !=
            KEY_RESULT_OK)
        {
            secret_key_free(secret_key);
            endpoint_config_free(config);
            return false;
        }
        // Takes ownership of the key
        endpoint_config_add_secret_key(&config, secret_key);
    }
    if (network == Network::Internet)
    {
        // Finds peers in the local network without internet access. iroh's DNS
        // servers are always used as well.
        config.discovery_cfg = DISCOVERY_CONFIG_MDNS;
    }

    // Without an address, iroh listens on all interfaces
    SocketAddrV4_t* address = nullptr;
    if (network == Network::Loopback)
    {
        config.relay_mode = RELAY_MODE_DISABLED;
        address = socket_addr_v4_default();
        socket_addr_v4_from_string("127.0.0.1:0", &address);
    }

    Endpoint_t* endpoint = endpoint_default();
    // Takes ownership of the address
    const auto result = endpoint_bind(&config, address, nullptr, &endpoint);
    endpoint_config_free(config);
    if (result != ENDPOINT_RESULT_OK)
    {
        endpoint_free(endpoint);
        return false;
    }
    m_ptr = endpoint;
    return true;
}

bool Endpoint::waitOnline(uint64_t timeout_ms)
{
    return endpoint_online(&m_ptr, timeout_ms) == ENDPOINT_RESULT_OK;
}

bool Endpoint::address(Address& out)
{
    endpoint_addr_free(out.release());
    return endpoint_addr(&m_ptr, out.ref()) == ENDPOINT_RESULT_OK;
}

bool Endpoint::accept(Connection& out)
{
    return endpoint_accept(&m_ptr, toSlice(m_alpn), out.ref()) ==
           ENDPOINT_RESULT_OK;
}

bool Endpoint::connect(Address& address, Connection& out)
{
    return endpoint_connect(&m_ptr, toSlice(m_alpn), address.release(),
                            out.ref()) == ENDPOINT_RESULT_OK;
}

QByteArray generateKey()
{
    SecretKey_t* key = secret_key_generate();
    // The name is wrong, this is hexadecimal
    const auto result = takeString(secret_key_as_base32(key));
    secret_key_free(key);
    return result;
}

bool write(SendStream& stream, const QByteArray& data)
{
    return send_stream_write_timeout(stream.ref(), toSlice(data),
                                     WRITE_TIMEOUT_MS) == ENDPOINT_RESULT_OK;
}

QByteArray read(RecvStream& stream, qint64 max_size,
                const std::atomic_bool& cancelled)
{
    QByteArray buffer(max_size, Qt::Uninitialized);
    void* bytes = buffer.data();
    const slice_mut_uint8_t slice = {static_cast<uint8_t*>(bytes),
                                     static_cast<size_t>(buffer.size())};
    for (uint64_t waited = 0; waited < READ_TIMEOUT_MS; waited += READ_POLL_MS)
    {
        if (cancelled)
        {
            return {};
        }
        const auto count =
            recv_stream_read_timeout(stream.ref(), slice, READ_POLL_MS);
        // -2 is a timeout, which doesn't lose any data
        if (count != -2)
        {
            buffer.truncate(count > 0 ? count : 0);
            return buffer;
        }
    }
    return {};
}

QByteArray readExactly(RecvStream& stream, qint64 size,
                       const std::atomic_bool& cancelled)
{
    QByteArray result;
    while (result.size() < size)
    {
        const auto chunk = read(stream, size - result.size(), cancelled);
        if (chunk.isEmpty())
        {
            break;
        }
        result += chunk;
    }
    return result;
}

}  // namespace Iroh
