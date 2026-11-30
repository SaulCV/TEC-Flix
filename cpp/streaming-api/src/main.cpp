#include "crow.h"
#include "crow/middlewares/cors.h"
#include "http_metrics_middleware.h"
#include "streaming/AsioQuotaClient.hpp"
#include "streaming/DashController.hpp"
#include "streaming/DashResourceStore.hpp"
#include "streaming/FFmpegTranscoder.hpp"
#include "streaming/SystemProcessRunner.hpp"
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
 * UploadService el transcodificador FFmpeg y el contador de compensaciones
 * no confirmadas, y registra las rutas con middleware de CORS y métricas.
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
    tecflix::streaming::SystemProcessRunner processRunner;
    tecflix::streaming::FFmpegTranscoder transcoder(processRunner);
    tecflix::streaming::UploadService service(
        quotaClient, storage, config.maxVideoBytes(),
        [&rollbackFailures] { rollbackFailures->Add(1); },
        &transcoder);

    crow::App<crow::CORSHandler, HttpMetricsMiddleware> app;

    // Habilita peticiones cross-origin y preflight OPTIONS desde el frontend.
    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
           .origin("*")
           .methods(crow::HTTPMethod::GET, crow::HTTPMethod::POST,
                    crow::HTTPMethod::Delete, crow::HTTPMethod::OPTIONS);

    app.get_middleware<HttpMetricsMiddleware>().init(meter);
    tecflix::streaming::registerUploadRoute(app, service);
    tecflix::streaming::registerDashRoute(app, dashResources);
    app.port(config.port()).multithreaded().run();
    return 0;
}