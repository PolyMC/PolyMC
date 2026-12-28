// SPDX-License-Identifier: GPL-3.0-only

#include <QByteArray>
#include <QTest>
#include <QtConcurrent>

#include <irohnet.h>

namespace
{
const QByteArray ALPN = "polymc/iroh-test/0";
constexpr uint64_t TIMEOUT_MS = 10000;

slice_ref_uint8_t toSlice(const QByteArray& data)
{
    const void* bytes = data.constData();
    return {static_cast<const uint8_t*>(bytes),
            static_cast<size_t>(data.size())};
}

// Binds to a random loopback port with relays off, so that peers can only
// reach each other directly.
EndpointResult_t bindLocal(Endpoint_t** endpoint)
{
    SocketAddrV4_t* address = socket_addr_v4_default();
    if (socket_addr_v4_from_string("127.0.0.1:0", &address) != ADDR_RESULT_OK)
    {
        socket_addr_v4_free(address);
        return ENDPOINT_RESULT_BIND_ERROR;
    }

    EndpointConfig_t config = endpoint_config_default();
    config.relay_mode = RELAY_MODE_DISABLED;
    endpoint_config_add_alpn(&config, toSlice(ALPN));

    // Takes ownership of the address
    auto result = endpoint_bind(&config, address, nullptr, endpoint);
    endpoint_config_free(config);
    return result;
}

EndpointResult_t send(SendStream_t* stream, const QByteArray& data)
{
    auto result = send_stream_write_timeout(&stream, toSlice(data), TIMEOUT_MS);
    if (result != ENDPOINT_RESULT_OK)
    {
        send_stream_free(stream);
        return result;
    }
    // Takes ownership of the stream
    return send_stream_finish(stream);
}

EndpointResult_t receive(RecvStream_t* stream, QByteArray& data)
{
    Vec_uint8_t buffer = rust_buffer_alloc(0);
    auto result = recv_stream_read_to_end_timeout(&stream, &buffer, 1024 * 1024,
                                                  TIMEOUT_MS);
    if (result == ENDPOINT_RESULT_OK)
    {
        const void* bytes = buffer.ptr;
        data = QByteArray(static_cast<const char*>(bytes),
                          static_cast<qsizetype>(buffer.len));
    }
    rust_buffer_free(buffer);
    recv_stream_free(stream);
    return result;
}
}  // namespace

class IrohTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    // Two peers in this process connect to each other and swap some data
    void test_exchangeBetweenPeers()
    {
        Endpoint_t* host = endpoint_default();
        Endpoint_t* guest = endpoint_default();
        QCOMPARE(bindLocal(&host), ENDPOINT_RESULT_OK);
        QCOMPARE(bindLocal(&guest), ENDPOINT_RESULT_OK);

        EndpointAddr_t hostAddress = endpoint_addr_default();
        QCOMPARE(endpoint_addr(&host, &hostAddress), ENDPOINT_RESULT_OK);
        QVERIFY(hostAddress.ip_addrs.len > 0);

        Connection_t* hostConnection = connection_default();
        auto accepted = QtConcurrent::run(&endpoint_accept, &host,
                                          toSlice(ALPN), &hostConnection);

        // Takes ownership of the address
        Connection_t* guestConnection = connection_default();
        QCOMPARE(endpoint_connect(&guest, toSlice(ALPN), hostAddress,
                                  &guestConnection),
                 ENDPOINT_RESULT_OK);
        QCOMPARE(accepted.result(), ENDPOINT_RESULT_OK);

        SendStream_t* guestSend = send_stream_default();
        RecvStream_t* guestRecv = recv_stream_default();
        QCOMPARE(connection_open_bi(&guestConnection, &guestSend, &guestRecv),
                 ENDPOINT_RESULT_OK);

        // The host only sees the stream once something was sent on it
        const QByteArray request = "sodium.jar";
        QCOMPARE(send(guestSend, request), ENDPOINT_RESULT_OK);

        SendStream_t* hostSend = send_stream_default();
        RecvStream_t* hostRecv = recv_stream_default();
        QCOMPARE(connection_accept_bi(&hostConnection, &hostSend, &hostRecv),
                 ENDPOINT_RESULT_OK);

        QByteArray receivedRequest;
        QCOMPARE(receive(hostRecv, receivedRequest), ENDPOINT_RESULT_OK);
        QCOMPARE(receivedRequest, request);

        // Large enough to need many packets, with embedded null bytes
        QByteArray file;
        for (int i = 0; i < 64 * 1024; i++)
        {
            file.append(static_cast<char>(i % 251));
        }
        QCOMPARE(send(hostSend, file), ENDPOINT_RESULT_OK);

        QByteArray receivedFile;
        QCOMPARE(receive(guestRecv, receivedFile), ENDPOINT_RESULT_OK);
        QCOMPARE(receivedFile, file);

        // These take ownership of their argument
        connection_close(guestConnection);
        QCOMPARE(connection_closed(hostConnection), ENDPOINT_RESULT_OK);
        endpoint_close(guest);
        endpoint_close(host);
    }
};

QTEST_GUILESS_MAIN(IrohTest)

#include "Iroh_test.moc"
