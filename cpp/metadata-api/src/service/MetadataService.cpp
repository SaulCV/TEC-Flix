#include "MetadataService.hpp"
#include "../utils/VideoValidator.hpp"
#include <algorithm>
#include <exception>

MetadataService::MetadataService(IVideoRepository& repository) : repo_(repository) {}

ServiceResult<bool> MetadataService::checkHealth() {
    try {
        repo_.ping();
        return ServiceResult<bool>::success(true, 200);
    } catch (const std::exception& e) {
        return ServiceResult<bool>::failure(503, e.what());
    }
}

ServiceResult<PaginatedVideos> MetadataService::getCatalog(const std::string& user, int page, int limit,
                                                           const std::string& sortBy, const std::string& order) {
    if (!VideoValidator::isValidSortField(sortBy)) {
        return ServiceResult<PaginatedVideos>::failure(400, "sortBy must be titulo, autor, or fecha_carga");
    }

    auto dir = VideoValidator::parseSortDirection(order);
    if (!dir) {
        return ServiceResult<PaginatedVideos>::failure(400, "order must be asc or desc");
    }

    CatalogQuery query;
    query.user = user;
    query.page = std::max(1, page);
    query.limit = std::clamp(limit, 1, 100);
    query.sortBy = sortBy;
    query.sortDir = *dir;

    try {
        return ServiceResult<PaginatedVideos>::success(repo_.findCatalog(query), 200);
    } catch (const std::exception& e) {
        return ServiceResult<PaginatedVideos>::failure(500, e.what());
    }
}

ServiceResult<Video> MetadataService::getVideoById(const std::string& id) {
    if (!VideoValidator::isValidObjectId(id)) {
        return ServiceResult<Video>::failure(400, "Invalid video ID format");
    }

    try {
        auto video = repo_.findById(id);
        if (!video) {
            return ServiceResult<Video>::failure(404, "Video not found");
        }
        return ServiceResult<Video>::success(std::move(*video), 200);
    } catch (const std::exception& e) {
        return ServiceResult<Video>::failure(500, e.what());
    }
}

ServiceResult<std::string> MetadataService::createVideo(CreateVideoInput input) {
    if (auto err = VideoValidator::validateCreateInput(input)) {
        return ServiceResult<std::string>::failure(400, *err);
    }

    try {
        std::string insertedId = repo_.insert(input);
        return ServiceResult<std::string>::success(std::move(insertedId), 201);
    } catch (const std::exception& e) {
        return ServiceResult<std::string>::failure(400, e.what());
    }
}

ServiceResult<bool> MetadataService::updateVideo(const std::string& id, UpdateVideoInput input) {
    if (!VideoValidator::isValidObjectId(id)) {
        return ServiceResult<bool>::failure(400, "Invalid video ID format");
    }
    if (auto err = VideoValidator::validateUpdateInput(input)) {
        return ServiceResult<bool>::failure(400, *err);
    }

    try {
        if (!repo_.update(id, input)) {
            return ServiceResult<bool>::failure(404, "Video not found");
        }
        return ServiceResult<bool>::success(true, 200);
    } catch (const std::exception& e) {
        return ServiceResult<bool>::failure(400, e.what());
    }
}

ServiceResult<bool> MetadataService::deleteVideo(const std::string& id) {
    if (!VideoValidator::isValidObjectId(id)) {
        return ServiceResult<bool>::failure(400, "Invalid video ID format");
    }

    try {
        if (!repo_.remove(id)) {
            return ServiceResult<bool>::failure(404, "Video not found");
        }
        return ServiceResult<bool>::success(true, 200);
    } catch (const std::exception& e) {
        return ServiceResult<bool>::failure(500, e.what());
    }
}