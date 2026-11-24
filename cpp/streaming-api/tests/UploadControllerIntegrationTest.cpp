#include "streaming/AsioQuotaClient.hpp"
#include "streaming/UploadController.hpp"

#include <asio.hpp>
#include <crow.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

using Tcp = asio::ip::tcp;

std::uint16_t reserveEphemeralPort() {
    asio::io_context context;
    Tcp::acceptor acceptor(context, Tcp::endpoint(asio::ip::address_v4::loopback(), 0));
    return acceptor.local_endpoint().port();
}

std::string baseUrl(std::uint16_t port) {
    return "http://127.0.0.1:" + std::to_string(port);
}

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        static std::atomic<unsigned long long> sequence{0};
        m_path = std::filesystem::temp_directory_path() /
                 ("tecflix-upload-http-" +
                  std::to_string(std::chrono::steady_clock::now()
                                     .time_since_epoch()
                                     .count()) +
                  "-" + std::to_string(sequence.fetch_add(1)));
        std::filesystem::create_directories(m_path);
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    const std::filesystem::path& path() const noexcept { return m_path; }

private:
    std::filesystem::path m_path;
};

enum class QuotaMode { Apply, Insufficient, MissingUser, DelayAfterApply };

struct TestMiddleware {
    struct context {};

    void before_handle(crow::request&, crow::response&, context&) {}
    void after_handle(crow::request&, crow::response&, context&) {}
};

class FakeUsersApi final {
public:
    explicit FakeUsersApi(QuotaMode mode, std::uint64_t initialUsed = 0,
                          std::uint64_t maxQuota = 1'000'000,
                          std::chrono::milliseconds delay = std::chrono::milliseconds(0))
        : m_mode(mode), m_usedBytes(initialUsed), m_maxQuota(maxQuota), m_delay(delay),
          m_port(reserveEphemeralPort()) {
        CROW_ROUTE(m_app, "/users/<string>/quota").methods("PATCH"_method)
        ([this](const crow::request& request, std::string) {
            const auto body = crow::json::load(request.body);
            if (!body || !body.has("delta_bytes")) {
                return crow::response(400, R"({"error":"invalid_request"})");
            }
            const std::int64_t delta = body["delta_bytes"].i();
            int status = 200;
            std::string responseBody;
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                if (m_mode == QuotaMode::MissingUser) {
                    status = 404;
                    responseBody = R"({"error":"user_not_found"})";
                } else if (m_mode == QuotaMode::Insufficient && delta > 0) {
                    status = 403;
                    responseBody = R"({"error":"quota_exceeded"})";
                } else if (delta > 0 &&
                           static_cast<std::uint64_t>(delta) > m_maxQuota - m_usedBytes) {
                    status = 403;
                    responseBody = R"({"error":"quota_exceeded"})";
                } else {
                    if (delta >= 0) {
                        m_usedBytes += static_cast<std::uint64_t>(delta);
                    } else {
                        const std::uint64_t reduction =
                            static_cast<std::uint64_t>(-(delta + 1)) + 1;
                        m_usedBytes = reduction > m_usedBytes ? 0 : m_usedBytes - reduction;
                    }
                    crow::json::wvalue success;
                    success["available_bytes"] = m_maxQuota - m_usedBytes;
                    success["used_bytes"] = m_usedBytes;
                    responseBody = success.dump();
                }
            }
            if (m_delay.count() > 0) {
                std::this_thread::sleep_for(m_delay);
            }
            return crow::response(status, responseBody);
        });
        m_app.loglevel(crow::LogLevel::Critical);
        m_server = m_app.bindaddr("127.0.0.1").port(m_port).run_async();
        m_app.wait_for_server_start();
    }

    ~FakeUsersApi() {
        m_app.stop();
        if (m_server.valid()) {
            m_server.wait();
        }
    }

    FakeUsersApi(const FakeUsersApi&) = delete;
    FakeUsersApi& operator=(const FakeUsersApi&) = delete;

    std::uint64_t usedBytes() const {
        std::lock_guard<std::mutex> lock(m_mutex);
        return m_usedBytes;
    }

    std::uint16_t port() const noexcept { return m_port; }

private:
    QuotaMode m_mode;
    mutable std::mutex m_mutex;
    std::uint64_t m_usedBytes;
    std::uint64_t m_maxQuota;
    std::chrono::milliseconds m_delay;
    std::uint16_t m_port;
    crow::SimpleApp m_app;
    std::future<void> m_server;
};

class UploadHttpServer final {
public:
    UploadHttpServer(const std::filesystem::path& storageRoot, QuotaMode quotaMode,
                     std::uint64_t maxVideoBytes = 4096,
                     std::chrono::milliseconds quotaTimeout = std::chrono::milliseconds(500),
                     std::chrono::milliseconds usersApiDelay = std::chrono::milliseconds(0),
                     VideoStorage::VideoIdGenerator idGenerator = {},
                     std::uint64_t initialUsed = 0)
        : usersApi(quotaMode, initialUsed, 1'000'000, usersApiDelay),
          quotaClient(baseUrl(usersApi.port()), quotaTimeout),
          storage(storageRoot, std::move(idGenerator)),
          service(quotaClient, storage, maxVideoBytes,
                  [this] { ++rollbackFailures; }),
          m_port(reserveEphemeralPort()) {
        registerUploadRoute(m_app, service);
        m_app.loglevel(crow::LogLevel::Critical);
        m_server = m_app.bindaddr("127.0.0.1").port(m_port).multithreaded().run_async();
        m_app.wait_for_server_start();
    }

    ~UploadHttpServer() {
        m_app.stop();
        if (m_server.valid()) {
            m_server.wait();
        }
    }

    UploadHttpServer(const UploadHttpServer&) = delete;
    UploadHttpServer& operator=(const UploadHttpServer&) = delete;

    FakeUsersApi usersApi;
    AsioQuotaClient quotaClient;
    VideoStorage storage;
    std::atomic<unsigned int> rollbackFailures{0};
    UploadService service;

    std::uint16_t port() const noexcept { return m_port; }

private:
    std::uint16_t m_port;
    crow::App<TestMiddleware> m_app;
    std::future<void> m_server;
};

struct HttpResult {
    int status{0};
    std::string body;
};

HttpResult sendRequest(std::uint16_t port, const std::string& path,
                       const std::string& contentType, const std::string& body,
                       bool includeContentLength = true) {
    asio::io_context context;
    Tcp::socket socket(context);
    socket.connect(Tcp::endpoint(asio::ip::address_v4::loopback(), port));

    std::string request = "POST " + path + " HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    request += "Connection: close\r\nContent-Type: " + contentType + "\r\n";
    if (includeContentLength) {
        request += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    request += "\r\n" + body;
    asio::write(socket, asio::buffer(request));

    asio::streambuf responseBuffer;
    asio::read_until(socket, responseBuffer, "\r\n\r\n");
    asio::error_code error;
    asio::read(socket, responseBuffer, asio::transfer_all(), error);
    EXPECT_EQ(error, asio::error::eof) << error.message();

    const std::string response(asio::buffers_begin(responseBuffer.data()),
                               asio::buffers_end(responseBuffer.data()));
    const std::size_t statusEnd = response.find(" ");
    const std::size_t headerEnd = response.find("\r\n\r\n");
    if (statusEnd == std::string::npos || headerEnd == std::string::npos) {
        ADD_FAILURE() << "Malformed HTTP response: " << response;
        return {};
    }
    HttpResult result;
    result.status = std::stoi(response.substr(statusEnd + 1, 3));
    result.body = response.substr(headerEnd + 4);
    return result;
}

std::string multipartBody(std::string_view filename, std::string_view content) {
    return "--upload-boundary\r\n"
           "Content-Disposition: form-data; name=\"file\"; filename=\"" +
           std::string(filename) +
           "\"\r\nContent-Type: application/octet-stream\r\n\r\n" +
           std::string(content) + "\r\n--upload-boundary--\r\n";
}

crow::json::rvalue jsonBody(const HttpResult& response) {
    return crow::json::load(response.body);
}

constexpr char kVideoId[] = "123e4567-e89b-42d3-a456-426614174000";

} // namespace

TEST(UploadControllerIntegrationTest, StoresExactBytesAndCommitsActualFileSizeToQuota) {
    TemporaryDirectory temporary;
    UploadHttpServer server(temporary.path(), QuotaMode::Apply);
    const std::string binaryContent("\0\x01video\xff", 8);
    const std::string body = multipartBody("clip.MP4", binaryContent);

    EXPECT_EQ(server.usersApi.usedBytes(), 0U);
    const HttpResult response = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary", body);

    ASSERT_EQ(response.status, 201) << response.body;
    const auto json = jsonBody(response);
    ASSERT_TRUE(json);
    const std::string videoId = json["video_id"].s();
    EXPECT_EQ(json["user_id"].s(), "alice");
    EXPECT_EQ(json["filename"].s(), "clip.MP4");
    EXPECT_EQ(json["bytes"].i(), static_cast<std::int64_t>(binaryContent.size()));
    EXPECT_EQ(server.usersApi.usedBytes(), binaryContent.size());

    const std::filesystem::path file =
        temporary.path() / "alice" / videoId / "source.mp4";
    EXPECT_EQ(json["storage_path"].s(),
              std::string("alice/") + videoId + "/source.mp4");
    std::ifstream input(file, std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string stored((std::istreambuf_iterator<char>(input)),
                             std::istreambuf_iterator<char>());
    EXPECT_EQ(stored, binaryContent);
    EXPECT_EQ(std::filesystem::file_size(file), binaryContent.size());
}

TEST(UploadControllerIntegrationTest, MapsValidationQuotaAndMissingUserErrors) {
    TemporaryDirectory temporary;
    UploadHttpServer server(temporary.path(), QuotaMode::Apply);

    const HttpResult missingLength = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary", "", false);
    EXPECT_EQ(missingLength.status, 411) << missingLength.body;
    EXPECT_EQ(jsonBody(missingLength)["error"].s(), "length_required");

    const std::string badExtension = multipartBody("movie.avi", "payload");
    const HttpResult unsupported = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary", badExtension);
    EXPECT_EQ(unsupported.status, 400) << unsupported.body;
    EXPECT_EQ(jsonBody(unsupported)["error"].s(), "unsupported_extension");

    const HttpResult invalidUser = sendRequest(
        server.port(), "/users/bad%25id/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "payload"));
    EXPECT_EQ(invalidUser.status, 400) << invalidUser.body;
    EXPECT_EQ(jsonBody(invalidUser)["error"].s(), "invalid_user_id");
    EXPECT_EQ(server.usersApi.usedBytes(), 0U);

    TemporaryDirectory missingRoot;
    UploadHttpServer missingUserServer(missingRoot.path(), QuotaMode::MissingUser);
    const HttpResult missingUser = sendRequest(
        missingUserServer.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "payload"));
    EXPECT_EQ(missingUser.status, 404) << missingUser.body;
    EXPECT_EQ(jsonBody(missingUser)["error"].s(), "user_not_found");

    TemporaryDirectory quotaRoot;
    UploadHttpServer insufficientServer(quotaRoot.path(), QuotaMode::Insufficient);
    const HttpResult insufficient = sendRequest(
        insufficientServer.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "payload"));
    EXPECT_EQ(insufficient.status, 403) << insufficient.body;
    const auto insufficientJson = jsonBody(insufficient);
    EXPECT_EQ(insufficientJson["error"].s(), "quota_exceeded");
    EXPECT_EQ(insufficientJson["required_bytes"].i(), 7);
    EXPECT_FALSE(insufficientJson.has("available_bytes"));
    EXPECT_TRUE(std::filesystem::is_empty(quotaRoot.path()));
}

TEST(UploadControllerIntegrationTest, RejectsOversizedBodyBeforeQuotaReservation) {
    TemporaryDirectory temporary;
    UploadHttpServer server(temporary.path(), QuotaMode::Apply, 1024);
    const std::string largeContent(1200, 'x');

    const HttpResult response = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("large.mp4", largeContent));

    EXPECT_EQ(response.status, 413) << response.body;
    EXPECT_EQ(jsonBody(response)["error"].s(), "payload_too_large");
    EXPECT_EQ(jsonBody(response)["max_bytes"].i(), 1024);
    EXPECT_EQ(server.usersApi.usedBytes(), 0U);
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(UploadControllerIntegrationTest, MapsQuotaTimeoutTo503WithoutWriting) {
    TemporaryDirectory temporary;
    UploadHttpServer server(temporary.path(), QuotaMode::DelayAfterApply, 4096,
                            std::chrono::milliseconds(30),
                            std::chrono::milliseconds(120));

    const HttpResult response = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "payload"));

    EXPECT_EQ(response.status, 503) << response.body;
    EXPECT_EQ(jsonBody(response)["error"].s(), "quota_service_unavailable");
    EXPECT_EQ(server.usersApi.usedBytes(), std::string("payload").size());
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(UploadControllerIntegrationTest, CompensatesQuotaAndCountsUnconfirmedRollback) {
    TemporaryDirectory temporary;
    const auto storageRoot = temporary.path() / "not-a-directory";
    {
        std::ofstream output(storageRoot);
        output << "block directory creation";
    }
    UploadHttpServer server(storageRoot, QuotaMode::Apply);

    const HttpResult response = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "payload"));

    EXPECT_EQ(response.status, 500) << response.body;
    EXPECT_EQ(jsonBody(response)["error"].s(), "storage_failure");
    EXPECT_EQ(server.usersApi.usedBytes(), 0U);
    EXPECT_EQ(server.rollbackFailures.load(), 0U);
}

TEST(UploadControllerIntegrationTest, PreservesConflictingFileAndCompensatesQuota) {
    TemporaryDirectory temporary;
    const std::filesystem::path existing =
        temporary.path() / "alice" / kVideoId / "source.mp4";
    std::filesystem::create_directories(existing.parent_path());
    {
        std::ofstream output(existing, std::ios::binary);
        output << "existing-content";
    }
    UploadHttpServer server(temporary.path(), QuotaMode::Apply, 4096,
                            std::chrono::milliseconds(500),
                            std::chrono::milliseconds(0),
                            [] { return kVideoId; });

    const HttpResult response = sendRequest(
        server.port(), "/users/alice/videos",
        "multipart/form-data; boundary=upload-boundary",
        multipartBody("movie.mp4", "new-content"));

    EXPECT_EQ(response.status, 409) << response.body;
    EXPECT_EQ(jsonBody(response)["error"].s(), "video_conflict");
    EXPECT_EQ(server.usersApi.usedBytes(), 0U);
    std::ifstream input(existing, std::ios::binary);
    const std::string preserved((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
    EXPECT_EQ(preserved, "existing-content");
}

TEST(UploadControllerIntegrationTest, ConcurrentUploadsCommitTheSumOfPublishedBytes) {
    TemporaryDirectory temporary;
    UploadHttpServer server(temporary.path(), QuotaMode::Apply);
    constexpr std::size_t uploadCount = 8;
    const std::vector<std::string> contents = {
        "a", "bb", "ccc", "dddd", "eeeee", "ffffff", "ggggggg", "hhhhhhhh"};
    std::vector<HttpResult> responses(uploadCount);
    std::vector<std::thread> requests;
    requests.reserve(uploadCount);
    for (std::size_t index = 0; index < uploadCount; ++index) {
        requests.emplace_back([&, index] {
            responses[index] = sendRequest(
                server.port(), "/users/alice/videos",
                "multipart/form-data; boundary=upload-boundary",
                multipartBody("parallel.mp4", contents[index]));
        });
    }
    for (auto& request : requests) {
        request.join();
    }

    std::uint64_t expectedUsed = 0;
    for (std::size_t index = 0; index < uploadCount; ++index) {
        ASSERT_EQ(responses[index].status, 201) << responses[index].body;
        expectedUsed += contents[index].size();
    }
    EXPECT_EQ(server.usersApi.usedBytes(), expectedUsed);
    std::size_t publishedDirectories = 0;
    for (const auto& entry : std::filesystem::directory_iterator(temporary.path() / "alice")) {
        if (entry.is_directory()) {
            ++publishedDirectories;
        }
    }
    EXPECT_EQ(publishedDirectories, uploadCount);
}

} // namespace tecflix::streaming
