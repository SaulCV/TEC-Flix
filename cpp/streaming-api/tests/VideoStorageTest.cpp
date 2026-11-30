#include "streaming/VideoStorage.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        m_path = std::filesystem::temp_directory_path() /
                 ("tecflix_video_storage_" + std::to_string(suffix));
        std::filesystem::create_directories(m_path);
    }

    ~TemporaryDirectory() {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    [[nodiscard]] const std::filesystem::path& path() const noexcept { return m_path; }

private:
    std::filesystem::path m_path;
};

std::string readFile(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(input),
                       std::istreambuf_iterator<char>());
}

std::size_t directoryEntryCount(const std::filesystem::path& path) {
    return static_cast<std::size_t>(
        std::distance(std::filesystem::directory_iterator(path),
                      std::filesystem::directory_iterator{}));
}

} // namespace

TEST(VideoStorageTest, GeneratesUuidV4AndBuildsStablePaths) {
    const std::string videoId = VideoStorage::generateVideoId();

    ASSERT_EQ(videoId.size(), 36);
    EXPECT_EQ(videoId[8], '-');
    EXPECT_EQ(videoId[13], '-');
    EXPECT_EQ(videoId[18], '-');
    EXPECT_EQ(videoId[23], '-');
    EXPECT_EQ(videoId[14], '4');
    EXPECT_NE(std::string("89ab").find(videoId[19]), std::string::npos);

    const VideoStorage storage("root", [] { return std::string("generated-id"); });
    EXPECT_EQ(storage.userDirectory("alice"), std::filesystem::path("root/alice"));
    EXPECT_EQ(storage.videoDirectory("alice", "video"),
              std::filesystem::path("root/alice/video"));
    EXPECT_EQ(VideoStorage::sourceFileName(".mp4"), "source.mp4");
}

TEST(VideoStorageTest, StoresExactBytesAtTheExpectedRelativePath) {
    TemporaryDirectory temporary;
    VideoStorage storage(temporary.path(), [] { return std::string("video-1"); });
    const std::string content("video\0bytes", 11);

    const StoreResult result = storage.store("alice", ".mp4", content);

    ASSERT_EQ(result.status, StorageStatus::Stored);
    EXPECT_EQ(result.videoId, "video-1");
    EXPECT_EQ(result.relativePath, "alice/video-1/source.mp4");
    EXPECT_EQ(readFile(result.directory / "source.mp4"), content);
    EXPECT_EQ(std::filesystem::file_size(result.directory / "source.mp4"), content.size());
}

TEST(VideoStorageTest, ExistingDestinationIsPreservedAndStagingIsRemoved) {
    TemporaryDirectory temporary;
    VideoStorage storage(temporary.path());
    const auto destination = storage.videoDirectory("alice", "video-1");
    std::filesystem::create_directories(destination);
    {
        std::ofstream existing(destination / "keep.txt", std::ios::binary);
        existing << "preexisting";
    }

    const StoreResult result = storage.store("alice", "video-1", ".mp4", "new-content");

    EXPECT_EQ(result.status, StorageStatus::DestinationExists);
    EXPECT_EQ(readFile(destination / "keep.txt"), "preexisting");
    EXPECT_EQ(directoryEntryCount(storage.userDirectory("alice")), 1);
}

TEST(VideoStorageTest, UnavailableExclusiveMoveFailsAndCleansOnlyItsStaging) {
    TemporaryDirectory temporary;
    VideoStorage storage(
        temporary.path(),
        [] { return std::string("video-1"); },
        [](const std::filesystem::path&, const std::filesystem::path&, std::string& error) {
            error = "unsupported";
            return ExclusiveMoveStatus::Unavailable;
        });

    const StoreResult result = storage.store("alice", ".mp4", "content");

    EXPECT_EQ(result.status, StorageStatus::ExclusiveUnavailable);
    EXPECT_FALSE(std::filesystem::exists(storage.userDirectory("alice")));
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(VideoStorageTest, RejectsUnsafePathComponentsBeforeCreatingFiles) {
    TemporaryDirectory temporary;
    VideoStorage storage(temporary.path());

    EXPECT_EQ(storage.store("../alice", "video", ".mp4", "x").status,
              StorageStatus::Failure);
    EXPECT_EQ(storage.store("alice", "video", "../mp4", "x").status,
              StorageStatus::Failure);
    EXPECT_FALSE(std::filesystem::exists(temporary.path() / "alice"));
}
    TEST(VideoStorageRemoveTest, RemovesPublishedVideoDirectoryAndReportsFreedBytes) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_storage_remove_ok";
    std::filesystem::remove_all(root);

    VideoStorage storage(root);
    const StoreResult stored = storage.store("kevin", ".mp4", "1234567890");
    ASSERT_TRUE(stored.isSuccess());

    // Simula subdirectorio DASH generado tras la subida
    std::filesystem::create_directories(stored.directory / "dash");

    const RemoveResult removed = storage.remove("kevin", stored.videoId);
    EXPECT_TRUE(removed.isSuccess());
    EXPECT_EQ(removed.status, RemoveStatus::Removed);
    EXPECT_EQ(removed.freedBytes, 10U);
    EXPECT_FALSE(std::filesystem::exists(stored.directory));
    EXPECT_FALSE(std::filesystem::exists(storage.userDirectory("kevin")));

    std::filesystem::remove_all(root);
}

    TEST(VideoStorageRemoveTest, ReturnsNotFoundWhenVideoDirectoryDoesNotExist) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_storage_remove_missing";
    std::filesystem::remove_all(root);

    VideoStorage storage(root);
    const RemoveResult removed =
        storage.remove("kevin", "11111111-1111-4111-8111-111111111111");
    EXPECT_FALSE(removed.isSuccess());
    EXPECT_EQ(removed.status, RemoveStatus::NotFound);
    EXPECT_EQ(removed.freedBytes, 0U);

    std::filesystem::remove_all(root);
}

    TEST(VideoStorageRemoveTest, RejectsInvalidUserOrVideoIdentifiers) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_storage_remove_invalid";
    VideoStorage storage(root);

    EXPECT_EQ(storage.remove("../escape", "valid-id").status, RemoveStatus::Failure);
    EXPECT_EQ(storage.remove("kevin", "../escape").status, RemoveStatus::Failure);
}

} // namespace tecflix::streaming
