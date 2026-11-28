#include "streaming/DashController.hpp"
#include "streaming/DashResourceStore.hpp"
#include "streaming/FFmpegTranscoder.hpp"
#include "streaming/SystemProcessRunner.hpp"

#include <asio.hpp>
#include <crow.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace tecflix::streaming {
namespace {

using Tcp = asio::ip::tcp;
constexpr char kVideoId[] = "62a1d205-72ce-4082-bd6e-c65af4047450";

struct TestMiddleware {
    struct context {};
    void before_handle(crow::request&, crow::response&, context&) {}
    void after_handle(crow::request&, crow::response&, context&) {}
};

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        m_path = std::filesystem::temp_directory_path() /
                 ("tecflix-dash-http-" + std::to_string(
                     std::chrono::steady_clock::now().time_since_epoch().count()));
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

std::uint16_t reservePort() {
    asio::io_context context;
    Tcp::acceptor acceptor(context, Tcp::endpoint(asio::ip::address_v4::loopback(), 0));
    return acceptor.local_endpoint().port();
}

void writeFile(const std::filesystem::path& path, const std::string& data) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(data.data(), static_cast<std::streamsize>(data.size()));
}

struct HttpResponse {
    int status{0};
    std::string headers;
    std::string body;
};

HttpResponse get(std::uint16_t port, const std::string& path) {
    asio::io_context context;
    Tcp::socket socket(context);
    socket.connect(Tcp::endpoint(asio::ip::address_v4::loopback(), port));
    const std::string request = "GET " + path +
        " HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n";
    asio::write(socket, asio::buffer(request));
    asio::streambuf buffer;
    asio::error_code error;
    asio::read(socket, buffer, asio::transfer_all(), error);
    EXPECT_EQ(error, asio::error::eof) << error.message();
    const std::string wire(asio::buffers_begin(buffer.data()), asio::buffers_end(buffer.data()));
    const auto boundary = wire.find("\r\n\r\n");
    if (boundary == std::string::npos) return {};
    HttpResponse response;
    response.status = std::stoi(wire.substr(wire.find(' ') + 1, 3));
    response.headers = wire.substr(0, boundary);
    response.body = wire.substr(boundary + 4);
    return response;
}

class DashHttpServer final {
public:
    explicit DashHttpServer(const std::filesystem::path& root,
                            DashResourceStore::FileOpenProbe probe = {})
        : m_store(root, std::move(probe)), m_port(reservePort()) {
        registerDashRoute(m_app, m_store);
        m_app.loglevel(crow::LogLevel::Critical);
        m_server = m_app.bindaddr("127.0.0.1").port(m_port).multithreaded().run_async();
        m_app.wait_for_server_start();
    }
    ~DashHttpServer() {
        m_app.stop();
        if (m_server.valid()) m_server.wait();
    }
    std::uint16_t port() const noexcept { return m_port; }
private:
    DashResourceStore m_store;
    std::uint16_t m_port;
    crow::App<TestMiddleware> m_app;
    std::future<void> m_server;
};

TEST(DashControllerIntegrationTest, ServesManifestAndRelativeM4sResources) {
    TemporaryDirectory temporary;
    const auto dash = temporary.path() / "alice" / kVideoId / "dash";
    const std::string manifest =
        "<MPD><BaseURL></BaseURL><SegmentTemplate initialization=\"init-stream0.m4s\" "
        "media=\"chunk-stream0-$Number%05d$.m4s\"/></MPD>";
    const std::string init("init\0bytes", 10);
    const std::string first("segment-one\0data", 16);
    const std::string second("segment-two\0data", 16);
    writeFile(dash / "manifest.mpd", manifest);
    writeFile(dash / "init-stream0.m4s", init);
    writeFile(dash / "chunk-stream0-00001.m4s", first);
    writeFile(dash / "chunk-stream0-00002.m4s", second);
    DashHttpServer server(temporary.path());
    const std::string prefix = "/users/alice/videos/" + std::string(kVideoId) + "/dash/";

    const auto mpd = get(server.port(), prefix + "manifest.mpd");
    EXPECT_EQ(mpd.status, 200);
    EXPECT_NE(mpd.headers.find("Content-Type: application/dash+xml"), std::string::npos);
    EXPECT_NE(mpd.headers.find("Content-Length: " + std::to_string(manifest.size())), std::string::npos);
    EXPECT_EQ(mpd.body, manifest);

    for (const auto& [name, expected] : std::vector<std::pair<std::string, std::string>>{
             {"init-stream0.m4s", init}, {"chunk-stream0-00001.m4s", first},
             {"chunk-stream0-00002.m4s", second}}) {
        const auto response = get(server.port(), prefix + name);
        EXPECT_EQ(response.status, 200);
        EXPECT_NE(response.headers.find("Content-Type: video/iso.segment"), std::string::npos);
        EXPECT_NE(response.headers.find("Content-Length: " + std::to_string(expected.size())),
                  std::string::npos);
        EXPECT_EQ(response.body, expected);
    }
}

TEST(DashControllerIntegrationTest, MapsInvalidMissingAndUnavailableResources) {
    TemporaryDirectory temporary;
    DashHttpServer server(temporary.path());
    const std::string base = "/users/alice/videos/" + std::string(kVideoId) + "/dash/";
    const auto invalid = get(server.port(), base + "other.m4s");
    EXPECT_EQ(invalid.status, 400);
    EXPECT_NE(invalid.body.find("invalid_resource"), std::string::npos);
    EXPECT_EQ(invalid.body.find(temporary.path().string()), std::string::npos);
    const auto encoded = get(server.port(), base + "manifest%2Empd");
    EXPECT_EQ(encoded.status, 400);
    EXPECT_NE(encoded.body.find("invalid_resource"), std::string::npos);

    const auto missing = get(server.port(), base + "manifest.mpd");
    EXPECT_EQ(missing.status, 404);
    EXPECT_NE(missing.body.find("resource_not_found"), std::string::npos);
    EXPECT_EQ(missing.body.find(temporary.path().string()), std::string::npos);

    // Un directorio DASH no puede abrirse como recurso regular; el nombre pedido
    // es válido, pero el sistema de archivos lo expone como directorio.
    std::filesystem::create_directories(temporary.path() / "alice" / kVideoId / "dash" /
                                        "init-stream0.m4s");
    const auto unavailable = get(server.port(), base + "init-stream0.m4s");
    EXPECT_EQ(unavailable.status, 404);
}

TEST(DashControllerIntegrationTest, ServesArtifactsGeneratedByRealFfmpegWhenAvailable) {
    const char* configuredPath = std::getenv("FFMPEG_PATH");
    const std::string ffmpeg = configuredPath && configuredPath[0] != '\0'
                                   ? configuredPath : "ffmpeg";
    SystemProcessRunner runner;
    if (runner.run(ffmpeg, {"-version"}).launchStatus != ProcessLaunchStatus::Launched)
        GTEST_SKIP() << "FFmpeg no disponible";

    TemporaryDirectory temporary;
    const std::string user = "alice";
    const auto video = temporary.path() / user / kVideoId;
    std::filesystem::create_directories(video);
    const auto input = temporary.path() / "synthetic.mp4";
    const auto generated = runner.run(ffmpeg,
        {"-hide_banner", "-v", "error", "-nostdin", "-y", "-f", "lavfi", "-i",
         "testsrc=duration=2:size=160x120:rate=8", "-pix_fmt", "yuv420p", input.string()});
    if (!generated.hasExitedSuccessfully())
        GTEST_SKIP() << "FFmpeg no pudo generar el fixture: " << generated.standardError;

    FFmpegTranscoder transcoder(runner);
    const auto transcode = transcoder.transcode(input, video / "dash",
        TranscodeConfig{std::chrono::seconds{1}, "libx264", "aac", ffmpeg});
    ASSERT_TRUE(transcode.isSuccess()) << transcode.getErrorMessage();
    DashHttpServer server(temporary.path());
    const std::string prefix = "/users/" + user + "/videos/" + kVideoId + "/dash/";
    const auto manifest = get(server.port(), prefix + "manifest.mpd");
    ASSERT_EQ(manifest.status, 200);
    EXPECT_NE(manifest.headers.find("Content-Type: application/dash+xml"), std::string::npos);
    EXPECT_NE(manifest.body.find("init-stream"), std::string::npos);
    EXPECT_NE(manifest.body.find("chunk-stream"), std::string::npos);

    std::size_t servedSegments = 0;
    for (const auto& entry : std::filesystem::directory_iterator(video / "dash")) {
        if (entry.path().extension() != ".m4s") continue;
        const auto response = get(server.port(), prefix + entry.path().filename().string());
        ASSERT_EQ(response.status, 200) << entry.path().filename().string();
        EXPECT_NE(response.headers.find("Content-Type: video/iso.segment"), std::string::npos);
        EXPECT_EQ(response.body.size(), std::filesystem::file_size(entry.path()));
        ++servedSegments;
    }
    EXPECT_GE(servedSegments, 2u);
}

TEST(DashControllerIntegrationTest, MapsPreflightReadFailureToJson500) {
    TemporaryDirectory temporary;
    const auto path = temporary.path() / "alice" / kVideoId / "dash" / "manifest.mpd";
    writeFile(path, "<MPD/>");
    DashHttpServer server(temporary.path(), [](const std::filesystem::path&,
                                                std::error_code& error) {
        error = std::make_error_code(std::errc::permission_denied);
        return false;
    });
    const auto response = get(server.port(), "/users/alice/videos/" +
        std::string(kVideoId) + "/dash/manifest.mpd");
    EXPECT_EQ(response.status, 500);
    EXPECT_NE(response.headers.find("Content-Type: application/json"), std::string::npos);
    EXPECT_NE(response.body.find("resource_unavailable"), std::string::npos);
    EXPECT_EQ(response.body.find(temporary.path().string()), std::string::npos);
}

TEST(DashControllerIntegrationTest, ConcurrentGetsDoNotModifyPublishedResources) {
    TemporaryDirectory temporary;
    const auto file = temporary.path() / "alice" / kVideoId / "dash" / "init-stream0.m4s";
    const std::string original("immutable\0segment", 18);
    writeFile(file, original);
    DashHttpServer server(temporary.path());
    const std::string path = "/users/alice/videos/" + std::string(kVideoId) +
                             "/dash/init-stream0.m4s";
    std::vector<std::future<HttpResponse>> requests;
    for (int i = 0; i < 6; ++i)
        requests.push_back(std::async(std::launch::async, [&] { return get(server.port(), path); }));
    for (auto& request : requests) {
        const auto response = request.get();
        EXPECT_EQ(response.status, 200);
        EXPECT_EQ(response.body, original);
    }
    std::ifstream input(file, std::ios::binary);
    const std::string after(std::istreambuf_iterator<char>(input), {});
    EXPECT_EQ(after, original);
}

} // namespace
} // namespace tecflix::streaming
