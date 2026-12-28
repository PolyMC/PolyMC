// SPDX-License-Identifier: GPL-3.0-only

#pragma once

#include <QByteArray>
#include <QString>

#include <atomic>
#include <cstdint>
#include <utility>

#include <irohnet.h>

// Owning wrappers around the C API of iroh. Everything here blocks, so it must
// not be used on the main thread.
namespace Iroh
{

enum class Network
{
    // Finds peers with the relays and DNS servers of iroh's developers, and
    // connects directly where possible
    Internet,
    // Only reachable from this computer. Used by the tests.
    Loopback
};

template <typename T, T* (*Create)(), void (*Free)(T*)>
class Handle
{
public:
    Handle() : m_ptr(Create())
    {
    }
    explicit Handle(T* ptr) : m_ptr(ptr)
    {
    }
    Handle(Handle&& other) noexcept : m_ptr(other.release())
    {
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle& operator=(Handle&&) = delete;
    ~Handle()
    {
        if (m_ptr)
        {
            Free(m_ptr);
        }
    }

    // The C API takes pointers to handles
    T** ref()
    {
        return &m_ptr;
    }
    // For functions that take ownership
    T* release()
    {
        return std::exchange(m_ptr, nullptr);
    }

private:
    T* m_ptr;
};

using Connection = Handle<Connection_t, connection_default, connection_free>;
using SendStream = Handle<SendStream_t, send_stream_default, send_stream_free>;
using RecvStream = Handle<RecvStream_t, recv_stream_default, recv_stream_free>;

class Address
{
public:
    Address() : m_addr(endpoint_addr_default())
    {
    }
    Address(const Address&) = delete;
    Address& operator=(const Address&) = delete;
    ~Address()
    {
        endpoint_addr_free(m_addr);
    }

    // iroh calls this format an endpoint ticket
    bool parse(const QByteArray& ticket);
    QByteArray toTicket() const;
    // Only identifies the endpoint, whose addresses have to be looked up. Stays
    // valid when they change, and doesn't reveal them to whoever reads it.
    QByteArray toPermanentTicket() const;
    // Adds the loopback addresses for every known port
    void addLoopback();

    EndpointAddr_t* ref()
    {
        return &m_addr;
    }
    EndpointAddr_t release()
    {
        return std::exchange(m_addr, endpoint_addr_default());
    }

private:
    EndpointAddr_t m_addr;
};

class Endpoint
{
public:
    Endpoint() = default;
    Endpoint(const Endpoint&) = delete;
    Endpoint& operator=(const Endpoint&) = delete;
    // Closes all connections
    ~Endpoint();

    // Endpoints with the same key have the same identity. Uses a new key if it
    // is empty.
    bool bind(Network network, const QByteArray& alpn,
              const QByteArray& key = {});
    bool waitOnline(uint64_t timeout_ms);
    bool address(Address& out);
    // Can't be cancelled, and the endpoint can't be closed while this runs
    bool accept(Connection& out);
    bool connect(Address& address, Connection& out);

private:
    QByteArray m_alpn;
    Endpoint_t* m_ptr = nullptr;
};

// Creates a key for Endpoint::bind(). Whoever has it can impersonate the
// endpoint.
QByteArray generateKey();

bool write(SendStream& stream, const QByteArray& data);

// Reads up to max_size bytes. Returns an empty array at the end of the stream,
// on errors, if the peer stops responding and if cancelled.
QByteArray read(RecvStream& stream, qint64 max_size,
                const std::atomic_bool& cancelled);
// Like read(), but returns fewer bytes only if there won't be any more
QByteArray readExactly(RecvStream& stream, qint64 size,
                       const std::atomic_bool& cancelled);

}  // namespace Iroh
