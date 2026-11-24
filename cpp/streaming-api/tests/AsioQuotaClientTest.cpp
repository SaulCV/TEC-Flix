#include "streaming/AsioQuotaClient.hpp"

#include <asio.hpp>
#include <crow.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <future>
#include <string>
#include <thread>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

using Tcp = asio::ip::tcp;

std::uint16_t reserveEphemeralPort() {
    asio::io_context context;
    Tcp::acceptor acceptor(context, Tcp::endpoint(asio::ip::address_v4::loopback(), 0));
    return acceptor.local_endpoint().port();
}

class CrowQuotaServer final {
public:
    CrowQuotaServer(int status, std::string body,
                    std::chrono::milliseconds responseDelay = std::chrono::milliseconds(0))
        : m_status(status), m_body(std::move(body)), m_responseDelay(responseDelay),
          m_port(reserveEphemeralPort()) {
        CROW_ROUTE(m_app, "/users/<string>/quota").methods("PATCH"_method)
        ([this](const crow::request&, std::string) {
            if (m_responseDelay.count() > 0) {
                std::this_thread::sleep_for(m_responseDelay);
            }
            return crow::response(m_status, m_body);
        });
        m_app.loglevel(crow::LogLevel::Critical);
        m_server = m_app.bindaddr("127.0.0.1").port(m_port).run_async();
        m_app.wait_for_server_start();
    }

    ~CrowQuotaServer() {
        m_app.stop();
        if (m_server.valid()) {
            m_server.wait();
        }
    }

    CrowQuotaServer(const CrowQuotaServer&) = delete;
    CrowQuotaServer& operator=(const CrowQuotaServer&) = delete;

    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }

private:
    int m_status;
    std::string m_body;
    std::chrono::milliseconds m_responseDelay;
    std::uint16_t m_port;
    crow::SimpleApp m_app;
    std::future<void> m_server;
};

class TruncatedResponseServer final {
public:
    TruncatedResponseServer()
        : m_acceptor(m_context,
                     Tcp::endpoint(asio::ip::address_v4::loopback(), 0)),
          m_port(m_acceptor.local_endpoint().port()) {
        m_thread = std::thread([this] { serveOneRequest(); });
    }

    ~TruncatedResponseServer() {
        if (m_thread.joinable()) {
            m_thread.join();
        }
    }

    TruncatedResponseServer(const TruncatedResponseServer&) = delete;
    TruncatedResponseServer& operator=(const TruncatedResponseServer&) = delete;

    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }
    [[nodiscard]] bool servedRequest() const noexcept { return m_servedRequest.load(); }
    [[nodiscard]] bool failed() const noexcept { return m_failed.load(); }

private:
    void serveOneRequest() noexcept {
        try {
            Tcp::socket socket(m_context);
            m_acceptor.accept(socket);

            asio::streambuf requestBuffer;
            asio::read_until(socket, requestBuffer, "\r\n\r\n");
            const std::string request(
                asio::buffers_begin(requestBuffer.data()),
                asio::buffers_end(requestBuffer.data()));
            const std::size_t headerEnd = request.find("\r\n\r\n");
            const std::size_t lengthHeader = request.find("Content-Length:");
            if (headerEnd == std::string::npos || lengthHeader == std::string::npos) {
                m_failed.store(true);
                return;
            }
            const std::size_t valueStart = lengthHeader + std::string("Content-Length:").size();
            const std::size_t valueEnd = request.find("\r\n", valueStart);
            const std::size_t contentLength = static_cast<std::size_t>(
                std::stoull(request.substr(valueStart, valueEnd - valueStart)));
            const std::size_t expectedRequestBytes = headerEnd + 4 + contentLength;
            while (requestBuffer.size() < expectedRequestBytes) {
                asio::read(socket, requestBuffer,
                           asio::transfer_exactly(expectedRequestBytes - requestBuffer.size()));
            }

            const std::string truncatedResponse =
                "HTTP/1.1 200 OK\r\nContent-Length: 100\r\nConnection: close\r\n\r\n{";
            asio::write(socket, asio::buffer(truncatedResponse));
            m_servedRequest.store(true);
            asio::error_code ignored;
            socket.shutdown(Tcp::socket::shutdown_both, ignored);
            socket.close(ignored);
        } catch (...) {
            m_failed.store(true);
        }
    }

    asio::io_context m_context;
    Tcp::acceptor m_acceptor;
    std::uint16_t m_port;
    std::thread m_thread;
    std::atomic<bool> m_servedRequest{false};
    std::atomic<bool> m_failed{false};
};

std::string baseUrl(std::uint16_t port) {
    return "http://127.0.0.1:" + std::to_string(port);
}

} // namespace

TEST(AsioQuotaClientTest, ParsesSuccessfulReservationAndAvailableBytes) {
    CrowQuotaServer server(200, R"({"available_bytes":1234})");
    AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::Applied) << result.message;
    ASSERT_TRUE(result.availableBytes.has_value());
    EXPECT_EQ(*result.availableBytes, 1234);
}

TEST(AsioQuotaClientTest, ParsesQuotaAndMissingUserStatusesWithoutJsonBodies) {
    {
        CrowQuotaServer server(403, "Storage quota exceeded");
        AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));
        const QuotaReservation result = client.reserve("alice", 128);
        EXPECT_EQ(result.status, QuotaReservationStatus::InsufficientQuota)
            << result.message;
        EXPECT_FALSE(result.availableBytes.has_value());
    }
    {
        CrowQuotaServer server(404, "User not found");
        AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));
        const QuotaReservation result = client.reserve("alice", 128);
        EXPECT_EQ(result.status, QuotaReservationStatus::UserNotFound) << result.message;
    }
}

TEST(AsioQuotaClientTest, PreservesAvailableBytesWhenQuotaRejectionIncludesIt) {
    CrowQuotaServer server(403, R"({"available_bytes":17})");
    AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::InsufficientQuota);
    ASSERT_TRUE(result.availableBytes.has_value());
    EXPECT_EQ(*result.availableBytes, 17U);
}

TEST(AsioQuotaClientTest, UnreadableSuccessfulResponseBodyIsUncertain) {
    CrowQuotaServer server(200, "not-json");
    AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::Uncertain);
    EXPECT_TRUE(result.reservationUncertain());
}

TEST(AsioQuotaClientTest, RefusedConnectionIsClassifiedAsConfirmedAbsent) {
    const std::uint16_t port = reserveEphemeralPort();
    AsioQuotaClient client(baseUrl(port), std::chrono::milliseconds(1000));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::ConnectionFailed);
    EXPECT_TRUE(result.reservationConfirmedAbsent());
}

TEST(AsioQuotaClientTest, TimeoutAfterSendingIsClassifiedAsUncertain) {
    CrowQuotaServer server(200, R"({"available_bytes":1234})",
                           std::chrono::milliseconds(150));
    AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(20));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::Uncertain);
    EXPECT_TRUE(result.reservationUncertain());
}

TEST(AsioQuotaClientTest, TruncatedResponseAfterRequestIsClassifiedAsUncertain) {
    TruncatedResponseServer server;
    AsioQuotaClient client(baseUrl(server.port()), std::chrono::milliseconds(1000));

    const QuotaReservation result = client.reserve("alice", 128);

    EXPECT_EQ(result.status, QuotaReservationStatus::Uncertain);
    EXPECT_TRUE(server.servedRequest());
    EXPECT_FALSE(server.failed());
}

TEST(AsioQuotaClientTest, RejectsInvalidUserAndBaseUrlWithoutSendingARequest) {
    AsioQuotaClient invalidUserClient("http://127.0.0.1:1",
                                      std::chrono::milliseconds(100));
    EXPECT_EQ(invalidUserClient.reserve("bad/user", 10).status,
              QuotaReservationStatus::ConnectionFailed);

    AsioQuotaClient invalidUrlClient("https://127.0.0.1:18080",
                                     std::chrono::milliseconds(100));
    EXPECT_EQ(invalidUrlClient.reserve("alice", 10).status,
              QuotaReservationStatus::ConnectionFailed);
}

} // namespace tecflix::streaming
