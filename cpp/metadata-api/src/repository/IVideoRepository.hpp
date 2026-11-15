#pragma once

#include "../models/VideoMetadata.hpp"
#include <optional>
#include <string>

class IVideoRepository {
public:
    virtual ~IVideoRepository() = default;

    virtual bool ping() = 0;
    virtual PaginatedVideos findCatalog(const CatalogQuery& query) = 0;
    virtual std::optional<Video> findById(const std::string& id) = 0;
    virtual std::string insert(const CreateVideoInput& input) = 0;
    virtual bool update(const std::string& id, const UpdateVideoInput& input) = 0;
    virtual bool remove(const std::string& id) = 0;
};