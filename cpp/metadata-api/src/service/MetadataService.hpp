#pragma once

#include "../models/VideoMetadata.hpp"
#include "../repository/IVideoRepository.hpp"
#include <string>

class MetadataService {
public:
    explicit MetadataService(IVideoRepository& repository);

    ServiceResult<bool> checkHealth();
    ServiceResult<PaginatedVideos> getCatalog(const std::string& user, int page, int limit,
                                              const std::string& sortBy, const std::string& order);
    ServiceResult<Video> getVideoById(const std::string& id);
    ServiceResult<std::string> createVideo(CreateVideoInput input);
    ServiceResult<bool> updateVideo(const std::string& id, UpdateVideoInput input);
    ServiceResult<bool> deleteVideo(const std::string& id);

private:
    IVideoRepository& repo_;
};