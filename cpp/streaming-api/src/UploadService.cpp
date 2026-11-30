#include "streaming/UploadService.hpp"

#include <filesystem>
#include <iostream>
#include <limits>
#include <system_error>
#include <utility>

namespace tecflix::streaming {

namespace {

UploadResult makeFailure(int status, const char* error, std::uint64_t maxBytes) {
    UploadResult result;
    result.httpStatus = status;
    result.error = error;
    result.maxBytes = maxBytes;
    return result;
}

} // namespace

UploadService::UploadService(IQuotaClient& quotaClient, VideoStorage& storage,
                             std::uint64_t maxVideoBytes,
                             RollbackFailureCallback rollbackFailureCallback,
                             FFmpegTranscoder* transcoder)
    : m_quotaClient(quotaClient), m_storage(storage), m_validator(maxVideoBytes),
      m_rollbackFailureCallback(std::move(rollbackFailureCallback)),
      m_transcoder(transcoder) {
}

/**
 * @brief Traduce un error de validación al resultado HTTP definido por DIPT-24.
 * @param error Categoría de validación que se produjo.
 * @return Resultado con estado HTTP y nombre JSON del error.
 */
UploadResult UploadService::validationFailure(UploadError error) const {
    UploadResult result = makeFailure(UploadValidator::httpStatusFor(error),
                                      UploadValidator::errorNameFor(error),
                                      m_validator.maxVideoBytes());
    return result;
}

/**
 * @brief Informa que no se pudo confirmar la compensación de cuota.
 *
 * La métrica registra la falta de confirmación; no determina si users-api
 * aplicó el delta negativo.
 */
void UploadService::reportRollbackFailure() const {
    std::cerr << "ERROR: streaming quota rollback was not confirmed; "
                 "the quota may remain reserved.\n";
    if (m_rollbackFailureCallback) {
        m_rollbackFailureCallback();
    }
}

UploadResult UploadService::upload(const UploadRequest& request) const {
    const UploadError lengthError = m_validator.checkContentLength(request.contentLength);
    if (lengthError != UploadError::None) {
        return validationFailure(lengthError);
    }

    const UploadError userError = m_validator.checkUserId(request.userId);
    if (userError != UploadError::None) {
        return validationFailure(userError);
    }

    const FilePartParse filePart =
        UploadValidator::parseFilePart(request.contentType, request.body);
    const UploadError partError = m_validator.checkFilePart(filePart);
    if (partError != UploadError::None) {
        return validationFailure(partError);
    }

    const UploadError extensionError = m_validator.checkExtension(filePart.filename);
    if (extensionError != UploadError::None) {
        return validationFailure(extensionError);
    }

    const auto fileBytes = static_cast<std::uint64_t>(filePart.content.size());
    const UploadError fileSizeError = m_validator.checkFileSize(fileBytes);
    if (fileSizeError != UploadError::None ||
        fileBytes > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        return validationFailure(UploadError::PayloadTooLarge);
    }

    const QuotaReservation reservation =
        m_quotaClient.reserve(request.userId, static_cast<std::int64_t>(fileBytes));
    switch (reservation.status) {
        case QuotaReservationStatus::InsufficientQuota: {
            UploadResult result = makeFailure(403, "quota_exceeded",
                                              m_validator.maxVideoBytes());
            result.requiredBytes = fileBytes;
            if (reservation.availableBytes.has_value()) {
                result.availableBytes = *reservation.availableBytes;
                result.hasAvailableBytes = true;
            }
            return result;
        }
        case QuotaReservationStatus::UserNotFound:
            return makeFailure(404, "user_not_found", m_validator.maxVideoBytes());
        case QuotaReservationStatus::ConnectionFailed:
        case QuotaReservationStatus::Uncertain:
            return makeFailure(503, "quota_service_unavailable",
                               m_validator.maxVideoBytes());
        case QuotaReservationStatus::Applied:
            break;
    }

    const std::string extension = UploadValidator::extractExtension(filePart.filename);
    const StoreResult stored =
        m_storage.store(request.userId, extension, filePart.content);
    if (!stored.isSuccess()) {
        const QuotaReservation compensation =
            m_quotaClient.reserve(request.userId, -static_cast<std::int64_t>(fileBytes));
        const bool rollbackConfirmed =
            compensation.status == QuotaReservationStatus::Applied;
        if (!rollbackConfirmed) {
            reportRollbackFailure();
        }

        const bool conflict = stored.status == StorageStatus::DestinationExists;
        UploadResult result = makeFailure(conflict ? 409 : 500,
                                          conflict ? "video_conflict" : "storage_failure",
                                          m_validator.maxVideoBytes());
        result.rollbackConfirmed = rollbackConfirmed;
        return result;
    }

    // Genera el manifiesto MPEG-DASH y los segmentos .m4s bajo <video_id>/dash
    // para que DashResourceStore pueda servirlos inmediatamente al reproducir.
    if (m_transcoder != nullptr) {
        const std::filesystem::path sourcePath =
            stored.directory / VideoStorage::sourceFileName(extension);
        const std::filesystem::path dashDirectory = stored.directory / "dash";
        const TranscodeResult transcoded =
            m_transcoder->transcode(sourcePath, dashDirectory, TranscodeConfig{});
        if (!transcoded.isSuccess()) {
            // Si la transcodificación falla, se limpia el directorio publicado y se
            // intenta compensar la cuota previamente reservada en users-api.
            std::error_code removeError;
            std::filesystem::remove_all(stored.directory, removeError);

            const QuotaReservation compensation = m_quotaClient.reserve(
                request.userId, -static_cast<std::int64_t>(fileBytes));
            const bool rollbackConfirmed =
                compensation.status == QuotaReservationStatus::Applied;
            if (!rollbackConfirmed) {
                reportRollbackFailure();
            }

            UploadResult result = makeFailure(
                500, "transcode_failure", m_validator.maxVideoBytes());
            result.rollbackConfirmed = rollbackConfirmed;
            return result;
        }
    }

    UploadResult result;
    result.httpStatus = 201;
    result.userId = request.userId;
    result.videoId = stored.videoId;
    result.bytes = fileBytes;
    result.filename = filePart.filename;
    result.storagePath = stored.relativePath;
    return result;
}


    DeleteResult UploadService::deleteVideo(std::string_view userId,
                                            std::string_view videoId) const {
    DeleteResult result;
    result.userId = std::string(userId);
    result.videoId = std::string(videoId);

    const UploadError userError = m_validator.checkUserId(userId);
    if (userError != UploadError::None) {
        result.httpStatus = UploadValidator::httpStatusFor(userError);
        result.error = UploadValidator::errorNameFor(userError);
        return result;
    }

    const UploadError videoIdError = m_validator.checkUserId(videoId);
    if (videoIdError != UploadError::None) {
        result.httpStatus = UploadValidator::httpStatusFor(videoIdError);
        result.error = "invalid_video_id";
        return result;
    }

    const RemoveResult removed = m_storage.remove(userId, videoId);
    if (removed.status == RemoveStatus::NotFound) {
        result.httpStatus = 404;
        result.error = "video_not_found";
        return result;
    }
    if (!removed.isSuccess()) {
        result.httpStatus = 500;
        result.error = "storage_failure";
        return result;
    }

    result.freedBytes = removed.freedBytes;
    if (removed.freedBytes > 0 &&
        removed.freedBytes <=
            static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
        const QuotaReservation compensation = m_quotaClient.reserve(
            result.userId, -static_cast<std::int64_t>(removed.freedBytes));
        result.quotaReleased =
            compensation.status == QuotaReservationStatus::Applied;
        if (!result.quotaReleased) {
            reportRollbackFailure();
        }
            } else {
                result.quotaReleased = true;
            }

    result.httpStatus = 200;
    return result;
}

} // namespace tecflix::streaming