#pragma once

#include "crow.h"
#include "crow/middlewares/cors.h"
#ifdef DELETE
#undef DELETE
#endif

#include "http_metrics_middleware.h"
#include "storage/SynchronizedUserRepository.hpp"

// Rutas internas entre instancias de users-api (Nginx las bloquea desde afuera):
//   GET  /internal/snapshot   -> archivo de datos completo (lo pide la réplica al arrancar)
//   POST /internal/replicate  -> aplica un cambio enviado por el primario (solo en la réplica)
class ReplicationController {
public:
    ReplicationController(SynchronizedUserRepository& storage, bool acceptsReplication);
    void registerRoutes(crow::App<HttpMetricsMiddleware, crow::CORSHandler>& app);

private:
    SynchronizedUserRepository& storage_;
    bool acceptsReplication_;
};
