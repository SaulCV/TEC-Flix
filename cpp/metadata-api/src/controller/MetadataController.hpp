#pragma once

#include "../service/MetadataService.hpp"
#include "crow.h"
#include "crow/middlewares/cors.h"
#include "http_metrics_middleware.h"
#include <opentelemetry/metrics/provider.h>
#ifdef DELETE
#undef DELETE
#endif

// Tipo de la aplicación Crow de metadata-api: métricas HTTP + CORS
using MetadataApp = crow::App<HttpMetricsMiddleware, crow::CORSHandler>;

class MetadataController {
public:
    explicit MetadataController(MetadataService& service);
    void registerRoutes(MetadataApp& app);

private:
    MetadataService& service_;
};
