#include "streaming/DashResourceStore.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>

namespace tecflix::streaming {
namespace {

constexpr char kVideoId[] = "62a1d205-72ce-4082-bd6e-c65af4047450";

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        m_path = std::filesystem::temp_directory_path() /
                 ("tecflix-dash-store-" + std::to_string(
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

void writeFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream output(path, std::ios::binary);
    output.write(content.data(), static_cast<std::streamsize>(content.size()));
}

TEST(DashResourceStoreTest, ValidatesCanonicalUuidV4) {
    EXPECT_TRUE(DashResourceStore::isValidVideoId(kVideoId));
    EXPECT_FALSE(DashResourceStore::isValidVideoId("62a1d205-72ce-1082-bd6e-c65af4047450"));
    EXPECT_FALSE(DashResourceStore::isValidVideoId("62a1d205-72ce-4082-7d6e-c65af4047450"));
    EXPECT_FALSE(DashResourceStore::isValidVideoId("../../etc/passwd"));
}

TEST(DashResourceStoreTest, ValidatesOnlyFfmpegDashResourceNames) {
    EXPECT_TRUE(DashResourceStore::isValidDashFileName("manifest.mpd"));
    EXPECT_TRUE(DashResourceStore::isValidDashFileName("init-stream0.m4s"));
    EXPECT_TRUE(DashResourceStore::isValidDashFileName("chunk-stream0-00001.m4s"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("init-stream.m4s"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("chunk-stream0-.m4s"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("chunk-stream0-1.m4s/../manifest.mpd"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("chunk-stream0-1%2em4s"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("C:\\secret.m4s"));
    EXPECT_FALSE(DashResourceStore::isValidDashFileName("other.m4s"));
}

TEST(DashResourceStoreTest, ResolvesOnlyRegularFilesBelowDashDirectory) {
    TemporaryDirectory temporary;
    const auto dash = temporary.path() / "alice" / kVideoId / "dash";
    const std::string binary("MPD\0bytes", 9);
    writeFile(dash / "manifest.mpd", binary);
    DashResourceStore store(temporary.path());

    const auto found = store.resolve("alice", kVideoId, "manifest.mpd");
    ASSERT_EQ(found.status, DashResourceStatus::Ready);
    EXPECT_EQ(found.path, std::filesystem::canonical(dash / "manifest.mpd"));

    EXPECT_EQ(store.resolve("bad/user", kVideoId, "manifest.mpd").status,
              DashResourceStatus::Invalid);
    EXPECT_EQ(store.resolve("alice", "not-a-uuid", "manifest.mpd").status,
              DashResourceStatus::Invalid);
    EXPECT_EQ(store.resolve("alice", kVideoId, "missing.m4s").status,
              DashResourceStatus::Invalid);
    EXPECT_EQ(store.resolve("alice", kVideoId, "chunk-stream0-00001.m4s").status,
              DashResourceStatus::NotFound);
    EXPECT_EQ(store.resolve("alice", kVideoId, "manifest.mpd/..").status,
              DashResourceStatus::Invalid);
}

TEST(DashResourceStoreTest, RejectsDirectoriesAndExternalSymlinks) {
    TemporaryDirectory temporary;
    const auto video = temporary.path() / "alice" / kVideoId;
    std::filesystem::create_directories(video / "dash");
    DashResourceStore store(temporary.path());
    EXPECT_EQ(store.resolve("alice", kVideoId, "manifest.mpd").status,
              DashResourceStatus::NotFound);

    const auto outside = temporary.path() / "outside";
    writeFile(outside / "manifest.mpd", "not-private");
    const auto link = video / "dash" / "manifest.mpd";
    std::error_code ec;
    std::filesystem::create_symlink(outside / "manifest.mpd", link, ec);
    if (ec) GTEST_SKIP() << "Symlinks unavailable: " << ec.message();
    EXPECT_EQ(store.resolve("alice", kVideoId, "manifest.mpd").status,
              DashResourceStatus::NotFound);
}

TEST(DashResourceStoreTest, RejectsDashDirectorySymlink) {
    TemporaryDirectory temporary;
    const auto video = temporary.path() / "alice" / kVideoId;
    const auto outside = temporary.path() / "elsewhere";
    std::filesystem::create_directories(video);
    writeFile(outside / "manifest.mpd", "not-private");
    std::error_code ec;
    std::filesystem::create_directory_symlink(outside, video / "dash", ec);
    if (ec) GTEST_SKIP() << "Directory symlinks unavailable: " << ec.message();
    EXPECT_EQ(DashResourceStore(temporary.path())
                  .resolve("alice", kVideoId, "manifest.mpd").status,
              DashResourceStatus::NotFound);
}

} // namespace
} // namespace tecflix::streaming
