#include "controller/MetadataController.hpp"
#include "repository/MongoVideoRepository.hpp"
#include "service/MetadataService.hpp"

#include <mongocxx/instance.hpp>
#include <mongocxx/pool.hpp>
#include <mongocxx/uri.hpp>
#include "telemetry.h"
#include <cstdlib>
#include <string>

Telemetry telemetry("metadata-api");

int main() {
    mongocxx::instance mongoInstance{};
    // Dirección de MongoDB: variable MONGODB_URI; por defecto, la instancia local
    const char* mongoUriEnv = std::getenv("MONGODB_URI");
    const std::string mongoUri = mongoUriEnv ? mongoUriEnv : "mongodb://localhost:27017";
    mongocxx::pool mongoPool{mongocxx::uri{mongoUri}};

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