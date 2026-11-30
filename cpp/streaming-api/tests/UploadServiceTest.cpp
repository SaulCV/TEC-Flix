#include "streaming/UploadService.hpp"
#include "streaming/UploadController.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

class TemporaryDirectory final {
public:
    TemporaryDirectory() {
        static std::atomic<unsigned long long> sequence{0};
        m_path = std::filesystem::temp_directory_path() /
                 ("tecflix-upload-service-" +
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

class ScriptedQuotaClient final : public IQuotaClient {
public:
    explicit ScriptedQuotaClient(std::vector<QuotaReservationStatus> outcomes)
        : m_outcomes(std::move(outcomes)) {}

    QuotaReservation reserve(const std::string&, std::int64_t deltaBytes) override {
        deltas.push_back(deltaBytes);
        const auto index = deltas.size() - 1;
        const QuotaReservationStatus status =
            index < m_outcomes.size() ? m_outcomes[index]
                                      : QuotaReservationStatus::Uncertain;
        return {status, "scripted result", availableBytes};
    }

    std::vector<std::int64_t> deltas;
    std::optional<std::uint64_t> availableBytes;

private:
    std::vector<QuotaReservationStatus> m_outcomes;
};

std::string multipartBody(std::string_view filename, std::string_view content) {
    return "--upload-boundary\r\n"
           "Content-Disposition: form-data; name=\"file\"; filename=\"" +
           std::string(filename) +
           "\"\r\nContent-Type: application/octet-stream\r\n\r\n" +
           std::string(content) + "\r\n--upload-boundary--\r\n";
}

UploadRequest requestFor(std::string userId = "alice",
                         std::string filename = "movie.mp4",
                         std::string content = "video-bytes") {
    UploadRequest request;
    request.userId = std::move(userId);
    request.contentType = "multipart/form-data; boundary=upload-boundary";
    request.body = multipartBody(filename, content);
    request.contentLength = std::to_string(request.body.size());
    return request;
}

std::vector<std::filesystem::path> entries(const std::filesystem::path& path) {
    std::vector<std::filesystem::path> result;
    if (std::filesystem::exists(path)) {
        for (const auto& entry : std::filesystem::directory_iterator(path)) {
            result.push_back(entry.path());
        }
    }
    return result;
}

constexpr char kVideoId[] = "123e4567-e89b-42d3-a456-426614174000";

} // namespace

TEST(UploadServiceTest, ValidatesBeforeReservingAndStoresExactBytes) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({QuotaReservationStatus::Applied});
    VideoStorage storage(temporary.path(), [] { return kVideoId; });
    UploadService service(quota, storage, 4096);
    const std::string binaryContent("\0\x01video\xff", 8);

    const UploadResult result = service.upload(requestFor("alice", "clip.MP4", binaryContent));

    ASSERT_EQ(result.httpStatus, 201);
    EXPECT_EQ(result.videoId, kVideoId);
    EXPECT_EQ(result.bytes, binaryContent.size());
    EXPECT_EQ(result.filename, "clip.MP4");
    ASSERT_EQ(quota.deltas.size(), 1U);
    EXPECT_EQ(quota.deltas.front(), static_cast<std::int64_t>(binaryContent.size()));
    std::ifstream input(temporary.path() / "alice" / kVideoId / "source.mp4",
                        std::ios::binary);
    ASSERT_TRUE(input.is_open());
    const std::string stored((std::istreambuf_iterator<char>(input)),
                             std::istreambuf_iterator<char>());
    EXPECT_EQ(stored, binaryContent);
}

TEST(UploadServiceTest, RejectsInvalidInputWithoutContactingQuotaOrStorage) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({});
    VideoStorage storage(temporary.path());
    UploadService service(quota, storage, 4096);
    UploadRequest request = requestFor("bad/user");

    const UploadResult result = service.upload(request);

    EXPECT_EQ(result.httpStatus, 400);
    EXPECT_EQ(result.error, "invalid_user_id");
    EXPECT_TRUE(quota.deltas.empty());
    EXPECT_TRUE(entries(temporary.path()).empty());
}

TEST(UploadServiceTest, MapsQuotaExceededAndMissingUserWithoutWriting) {
    {
        TemporaryDirectory temporary;
        ScriptedQuotaClient quota({QuotaReservationStatus::InsufficientQuota});
        quota.availableBytes = 17;
        VideoStorage storage(temporary.path());
        UploadService service(quota, storage, 4096);

        const UploadResult result = service.upload(requestFor());

        EXPECT_EQ(result.httpStatus, 403);
        EXPECT_EQ(result.error, "quota_exceeded");
        EXPECT_EQ(result.availableBytes, 17U);
        EXPECT_TRUE(result.hasAvailableBytes);
        EXPECT_TRUE(entries(temporary.path()).empty());
        EXPECT_EQ(quota.deltas.size(), 1U);
    }
    {
        TemporaryDirectory temporary;
        ScriptedQuotaClient quota({QuotaReservationStatus::UserNotFound});
        VideoStorage storage(temporary.path());
        UploadService service(quota, storage, 4096);

        const UploadResult result = service.upload(requestFor());

        EXPECT_EQ(result.httpStatus, 404);
        EXPECT_EQ(result.error, "user_not_found");
        EXPECT_TRUE(entries(temporary.path()).empty());
        EXPECT_EQ(quota.deltas.size(), 1U);
    }
}

TEST(UploadServiceTest, TreatsTimeoutAndConnectionFailureAsUnavailableWithoutWriting) {
    for (const QuotaReservationStatus status : {QuotaReservationStatus::Uncertain,
                                               QuotaReservationStatus::ConnectionFailed}) {
        TemporaryDirectory temporary;
        ScriptedQuotaClient quota({status});
        VideoStorage storage(temporary.path());
        UploadService service(quota, storage, 4096);

        const UploadResult result = service.upload(requestFor());

        EXPECT_EQ(result.httpStatus, 503);
        EXPECT_EQ(result.error, "quota_service_unavailable");
        EXPECT_TRUE(entries(temporary.path()).empty());
        EXPECT_EQ(quota.deltas.size(), 1U);
    }
}

TEST(UploadServiceTest, CompensatesConfirmedReservationAfterStorageFailure) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({QuotaReservationStatus::Applied,
                               QuotaReservationStatus::Applied});
    VideoStorage storage(
        temporary.path(), [] { return kVideoId; },
        [](const std::filesystem::path&, const std::filesystem::path&,
           std::string& error) {
            error = "injected publication failure";
            return ExclusiveMoveStatus::Failed;
        });
    UploadService service(quota, storage, 4096);

    const UploadResult result = service.upload(requestFor());

    EXPECT_EQ(result.httpStatus, 500);
    EXPECT_EQ(result.error, "storage_failure");
    EXPECT_TRUE(result.rollbackConfirmed);
    ASSERT_EQ(quota.deltas.size(), 2U);
    EXPECT_EQ(quota.deltas[0], 11);
    EXPECT_EQ(quota.deltas[1], -11);
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(UploadServiceTest, DoesNotClaimRollbackWhenCompensationIsUnconfirmed) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({QuotaReservationStatus::Applied,
                               QuotaReservationStatus::Uncertain});
    VideoStorage storage(
        temporary.path(), [] { return kVideoId; },
        [](const std::filesystem::path&, const std::filesystem::path&,
           std::string& error) {
            error = "injected publication failure";
            return ExclusiveMoveStatus::Failed;
        });
    std::atomic<unsigned int> rollbackFailures{0};
    UploadService service(quota, storage, 4096,
                          [&rollbackFailures] { ++rollbackFailures; });

    const UploadResult result = service.upload(requestFor());

    EXPECT_EQ(result.httpStatus, 500);
    EXPECT_EQ(result.error, "storage_failure");
    EXPECT_FALSE(result.rollbackConfirmed);
    EXPECT_EQ(rollbackFailures.load(), 1U);
    ASSERT_EQ(quota.deltas.size(), 2U);
    EXPECT_EQ(quota.deltas[1], -11);
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(UploadServiceTest, ExclusivePublicationUnavailableIsStorageFailure) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({QuotaReservationStatus::Applied,
                               QuotaReservationStatus::Applied});
    VideoStorage storage(
        temporary.path(), [] { return kVideoId; },
        [](const std::filesystem::path&, const std::filesystem::path&,
           std::string& error) {
            error = "exclusive move is unavailable";
            return ExclusiveMoveStatus::Unavailable;
        });
    UploadService service(quota, storage, 4096);

    const UploadResult result = service.upload(requestFor());

    EXPECT_EQ(result.httpStatus, 500);
    EXPECT_EQ(result.error, "storage_failure");
    EXPECT_TRUE(result.rollbackConfirmed);
    ASSERT_EQ(quota.deltas.size(), 2U);
    EXPECT_EQ(quota.deltas[1], -11);
    EXPECT_TRUE(std::filesystem::is_empty(temporary.path()));
}

TEST(UploadServiceTest, PreservesExistingVideoWhenConflictRollbackIsConfirmed) {
    TemporaryDirectory temporary;
    ScriptedQuotaClient quota({QuotaReservationStatus::Applied,
                               QuotaReservationStatus::Applied});
    VideoStorage storage(temporary.path(), [] { return kVideoId; });
    const auto existingDirectory = storage.videoDirectory("alice", kVideoId);
    std::filesystem::create_directories(existingDirectory);
    const auto existingFile = existingDirectory / "source.mp4";
    {
        std::ofstream output(existingFile, std::ios::binary);
        output << "do-not-overwrite";
    }
    UploadService service(quota, storage, 4096);

    const UploadResult result = service.upload(requestFor());

    EXPECT_EQ(result.httpStatus, 409);
    EXPECT_EQ(result.error, "video_conflict");
    EXPECT_TRUE(result.rollbackConfirmed);
    std::ifstream input(existingFile, std::ios::binary);
    const std::string preserved((std::istreambuf_iterator<char>(input)),
                                std::istreambuf_iterator<char>());
    EXPECT_EQ(preserved, "do-not-overwrite");
    EXPECT_EQ(entries(storage.userDirectory("alice")).size(), 1U);
}

    namespace {

    class StubDeleteQuotaClient final : public IQuotaClient {
    public:
        QuotaReservationStatus nextStatus{QuotaReservationStatus::Applied};
        std::vector<std::pair<std::string, std::int64_t>> calls;

        QuotaReservation reserve(const std::string& userId, std::int64_t deltaBytes) override {
            calls.emplace_back(userId, deltaBytes);
            QuotaReservation reservation;
            reservation.status = nextStatus;
            return reservation;
        }
    };

} // namespace

TEST(UploadServiceDeleteTest, DeletesStoredVideoAndReleasesQuotaInUsersApi) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_service_delete_ok";
    std::filesystem::remove_all(root);

    StubDeleteQuotaClient quotaClient;
    VideoStorage storage(root);
    UploadService service(quotaClient, storage, 1024 * 1024);

    const StoreResult stored = storage.store("kevin", ".mp4", "abcdefghijkl");
    ASSERT_TRUE(stored.isSuccess());

    const DeleteResult deleted = service.deleteVideo("kevin", stored.videoId);
    EXPECT_EQ(deleted.httpStatus, 200);
    EXPECT_EQ(deleted.freedBytes, 12U);
    EXPECT_TRUE(deleted.quotaReleased);
    ASSERT_EQ(quotaClient.calls.size(), 1U);
    EXPECT_EQ(quotaClient.calls[0].first, "kevin");
    EXPECT_EQ(quotaClient.calls[0].second, -12);

    std::filesystem::remove_all(root);
}

TEST(UploadServiceDeleteTest, KeepsSuccessWhenQuotaCompensationIsUnconfirmed) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_service_delete_unconfirmed";
    std::filesystem::remove_all(root);

    StubDeleteQuotaClient quotaClient;
    quotaClient.nextStatus = QuotaReservationStatus::ConnectionFailed;
    bool rollbackReported = false;

    VideoStorage storage(root);
    UploadService service(quotaClient, storage, 1024 * 1024,
                          [&rollbackReported] { rollbackReported = true; });

    const StoreResult stored = storage.store("kevin", ".mp4", "12345");
    ASSERT_TRUE(stored.isSuccess());

    const DeleteResult deleted = service.deleteVideo("kevin", stored.videoId);
    EXPECT_EQ(deleted.httpStatus, 200);
    EXPECT_EQ(deleted.freedBytes, 5U);
    EXPECT_FALSE(deleted.quotaReleased);
    EXPECT_TRUE(rollbackReported);

    std::filesystem::remove_all(root);
}

TEST(UploadServiceDeleteTest, ReturnsNotFoundAndBadRequestForMissingOrInvalidIds) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_service_delete_errors";
    std::filesystem::remove_all(root);

    StubDeleteQuotaClient quotaClient;
    VideoStorage storage(root);
    UploadService service(quotaClient, storage, 1024 * 1024);

    const DeleteResult notFound =
        service.deleteVideo("kevin", "22222222-2222-4222-8222-222222222222");
    EXPECT_EQ(notFound.httpStatus, 404);
    EXPECT_EQ(notFound.error, "video_not_found");
    EXPECT_TRUE(quotaClient.calls.empty());

    const DeleteResult badUser = service.deleteVideo("bad/user", "valid-id");
    EXPECT_EQ(badUser.httpStatus, 400);

    const DeleteResult badVideo = service.deleteVideo("kevin", "bad/video");
    EXPECT_EQ(badVideo.httpStatus, 400);
    EXPECT_EQ(badVideo.error, "invalid_video_id");

    std::filesystem::remove_all(root);
}

    namespace {

class FailingTranscoder final : public FFmpegTranscoder {
public:
    TranscodeResult transcode(const std::filesystem::path&,
                              const std::filesystem::path&,
                              const TranscodeConfig&) const override {
        TranscodeResult failed;
        failed.status = TranscodeStatus::Failed;
        failed.error = "simulated ffmpeg failure";
        return failed;
    }
};

} // namespace

TEST(UploadServiceTranscodeTest, RollsBackStorageAndQuotaWhenTranscodingFails) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_service_transcode_fail";
    std::filesystem::remove_all(root);

    StubDeleteQuotaClient quotaClient;
    VideoStorage storage(root);
    FailingTranscoder failingTranscoder;
    UploadService service(quotaClient, storage, 1024 * 1024, {}, &failingTranscoder);

    UploadRequest req;
    req.userId = "kevin";
    req.contentType = "multipart/form-data; boundary=----BoundaryTest";
    req.body =
        "------BoundaryTest\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"clip.mp4\"\r\n"
        "Content-Type: video/mp4\r\n\r\n"
        "0123456789\r\n"
        "------BoundaryTest--\r\n";
    req.contentLength = std::to_string(req.body.size());

    const UploadResult result = service.upload(req);
    EXPECT_EQ(result.httpStatus, 500);
    EXPECT_EQ(result.error, "transcode_failure");
    EXPECT_TRUE(result.rollbackConfirmed);
    ASSERT_EQ(quotaClient.calls.size(), 2U);
    EXPECT_EQ(quotaClient.calls[0].second, 10);
    EXPECT_EQ(quotaClient.calls[1].second, -10);

    std::filesystem::remove_all(root);
}

TEST(UploadControllerHttpTest, HandlesPostAndDeleteRoutesInCrow) {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "tecflix_controller_http";
    std::filesystem::remove_all(root);

    StubDeleteQuotaClient quotaClient;
    VideoStorage storage(root);
    UploadService service(quotaClient, storage, 1024 * 1024);

    crow::SimpleApp app;
    registerUploadRoute(app, service);
    app.validate();

    // POST válido
    crow::request postReq;
    crow::response postRes;
    postReq.method = crow::HTTPMethod::POST;
    postReq.url = "/users/kevin/videos";
    postReq.add_header("Content-Type", "multipart/form-data; boundary=----BoundaryCtrl");
    postReq.body =
        "------BoundaryCtrl\r\n"
        "Content-Disposition: form-data; name=\"file\"; filename=\"video.mp4\"\r\n"
        "Content-Type: video/mp4\r\n\r\n"
        "payload-bytes\r\n"
        "------BoundaryCtrl--\r\n";
    postReq.add_header("Content-Length", std::to_string(postReq.body.size()));
    app.handle_full(postReq, postRes);
    EXPECT_EQ(postRes.code, 201);

    const auto parsed = crow::json::load(postRes.body);
    ASSERT_TRUE(parsed);
    const std::string videoId = parsed["video_id"].s();

    // DELETE exitoso
    crow::request delReq;
    crow::response delRes;
    delReq.method = crow::HTTPMethod::Delete;
    delReq.url = "/users/kevin/videos/" + videoId;
    app.handle_full(delReq, delRes);
    EXPECT_EQ(delRes.code, 200);

    // DELETE de video ya eliminado -> 404
    crow::request missingReq;
    crow::response missingRes;
    missingReq.method = crow::HTTPMethod::Delete;
    missingReq.url = "/users/kevin/videos/" + videoId;
    app.handle_full(missingReq, missingRes);
    EXPECT_EQ(missingRes.code, 404);

    std::filesystem::remove_all(root);
}

} // namespace tecflix::streaming
