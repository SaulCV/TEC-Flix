#pragma once

#include "IVideoRepository.hpp"
#include <mongocxx/pool.hpp>
#include <string>

class MongoVideoRepository : public IVideoRepository {
public:
    MongoVideoRepository(mongocxx::pool& pool, std::string dbName, std::string collectionName);

    void ensureIndexes();
    bool ping() override;
    PaginatedVideos findCatalog(const CatalogQuery& query) override;
    std::optional<Video> findById(const std::string& id) override;
    std::string insert(const CreateVideoInput& input) override;
    bool update(const std::string& id, const UpdateVideoInput& input) override;
    bool remove(const std::string& id) override;

private:
    mongocxx::pool& pool_;
    std::string dbName_;
    std::string collectionName_;
};