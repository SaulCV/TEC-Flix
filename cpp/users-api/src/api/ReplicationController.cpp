#include "api/ReplicationController.hpp"

#include "replication/UserCodec.hpp"

#include <exception>

namespace {
constexpr int kOk = 200;
constexpr int kBadRequest = 400;
constexpr int kConflict = 409;
constexpr int kInternalError = 500;
}  // namespace

ReplicationController::ReplicationController(SynchronizedUserRepository& storage, bool acceptsReplication)
    : storage_(storage), acceptsReplication_(acceptsReplication) {}

void ReplicationController::registerRoutes(crow::App<HttpMetricsMiddleware, crow::CORSHandler>& app) {
    CROW_ROUTE(app, "/internal/snapshot").methods("GET"_method)([this]() {
        try {
            crow::response res(kOk, storage_.readSnapshot());
            res.set_header("Content-Type", "application/octet-stream");
            return res;
        } catch (const std::exception&) {
            return crow::response(kInternalError, R"({"error": "Snapshot unavailable"})");
        }
    });

    CROW_ROUTE(app, "/internal/replicate").methods("POST"_method)([this](const crow::request& req) {
        if (!acceptsReplication_) {
            return crow::response(kConflict, R"({"error": "Only a replica accepts replicated changes"})");
        }
        const auto user = UserCodec::fromJson(req.body);
        if (!user) {
            return crow::response(kBadRequest, R"({"error": "Invalid user payload"})");
        }
        storage_.upsert(*user);
        return crow::response(kOk, R"({"status": "replicated"})");
    });
}
