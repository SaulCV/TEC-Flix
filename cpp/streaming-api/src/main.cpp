#include "crow.h"
#include "http_metrics_middleware.h"
#include "streaming/AsioQuotaClient.hpp"
#include "streaming/DashController.hpp"
#include "streaming/DashResourceStore.hpp"
#include "streaming/UploadConfig.hpp"
#include "streaming/UploadController.hpp"
#include "streaming/UploadService.hpp"
#include "streaming/VideoStorage.hpp"
#include "telemetry.h"

#include <opentelemetry/metrics/sync_instruments.h>

/**
 * @brief Configura y ejecuta el servidor HTTP de streaming-api.
 *
 * Construye las dependencias compartidas del servicio, conecta a
 * UploadService el contador de compensaciones no confirmadas y registra la ruta
 * con middleware de métricas.
 * @return 0 cuando el servidor termina normalmente.
 */
int main() {
    const tecflix::streaming::UploadConfig config =
        tecflix::streaming::UploadConfig::fromEnvironment();
    Telemetry telemetry("streaming-api");
    const auto meter = telemetry.getMeter();
    auto rollbackFailures = meter->CreateUInt64Counter(
        "streaming.quota_rollback_failures",
        "Compensaciones de cuota de carga no confirmadas", "1");

    tecflix::streaming::AsioQuotaClient quotaClient(config.usersApiBaseUrl(),
                                                    config.quotaTimeout());
    tecflix::streaming::VideoStorage storage(config.storageRoot());
    const tecflix::streaming::DashResourceStore dashResources(config.storageRoot());
    tecflix::streaming::UploadService service(
        quotaClient, storage, config.maxVideoBytes(),
        [&rollbackFailures] { rollbackFailures->Add(1); });

    crow::App<HttpMetricsMiddleware> app;
    app.get_middleware<HttpMetricsMiddleware>().init(meter);
    tecflix::streaming::registerUploadRoute(app, service);
    tecflix::streaming::registerDashRoute(app, dashResources);
    app.port(config.port()).multithreaded().run();
    return 0;
}
