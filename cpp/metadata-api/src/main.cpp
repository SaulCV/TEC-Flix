#include "controller/MetadataController.hpp"
#include "repository/MongoVideoRepository.hpp"
#include "service/MetadataService.hpp"

#include <mongocxx/instance.hpp>
#include <mongocxx/pool.hpp>
#include <mongocxx/uri.hpp>
#include "telemetry.h"

Telemetry telemetry("metadata-api");

int main() {
    mongocxx::instance mongoInstance{};
    mongocxx::pool mongoPool{mongocxx::uri{"mongodb://localhost:27017"}};

    MongoVideoRepository repository(mongoPool, "canal_videos", "videos");
    repository.ensureIndexes();

    MetadataService service(repository);
    MetadataController controller(service);

    MetadataApp app;
    app.get_middleware<HttpMetricsMiddleware>().init(telemetry.getMeter());
    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    controller.registerRoutes(app);

    app.port(18081).multithreaded().run();
}