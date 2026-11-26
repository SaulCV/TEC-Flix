#include "api/ReplicationController.hpp"
#include "api/UserController.hpp"
#include "config/ServerConfig.hpp"
#include "http_metrics_middleware.h"
#include "replication/ReplicatingUserRepository.hpp"
#include "replication/ReplicationClient.hpp"
#include "service/UserService.hpp"
#include "storage/BTreeUserRepository.hpp"
#include "storage/SynchronizedUserRepository.hpp"
#include "telemetry.h"

#include <iostream>
#include <memory>

int main() {
    Telemetry telemetry("users-api");
    auto span = telemetry.getTracer()->StartSpan("users-api.startup");

    const ServerConfig config = ServerConfig::fromEnvironment();

    // La réplica copia el archivo del primario antes de abrir su árbol B
    if (config.isReplica()) {
        ReplicationClient primary(config.primaryUrl());
        if (primary.downloadSnapshot(config.dataFile())) {
            std::cout << "[replicacion] Copia inicial recibida del primario" << std::endl;
        } else {
            std::cerr << "[replicacion] El primario no respondió; se usa el archivo local" << std::endl;
        }
    }

    BTreeUserRepository btree(config.dataFile());
    SynchronizedUserRepository storage(btree, config.dataFile());

    // En el primario con réplica configurada, cada cambio se envía también a la réplica
    std::unique_ptr<ReplicationClient> replicaClient;
    std::unique_ptr<ReplicatingUserRepository> replicating;
    IUserRepository* repository = &storage;
    if (!config.isReplica() && !config.replicaUrl().empty()) {
        replicaClient = std::make_unique<ReplicationClient>(config.replicaUrl());
        replicating = std::make_unique<ReplicatingUserRepository>(storage, *replicaClient);
        repository = replicating.get();
    }

    UserService service(*repository);
    UserController controller(service);
    ReplicationController replication(storage, config.isReplica());

    crow::App<HttpMetricsMiddleware, crow::CORSHandler> app;
    app.get_middleware<HttpMetricsMiddleware>().init(telemetry.getMeter());

    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    controller.registerRoutes(app);
    replication.registerRoutes(app);

    span->End();
    app.port(config.port()).multithreaded().run();
}
