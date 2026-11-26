#include "api/UserController.hpp"
#include "http_metrics_middleware.h"
#include "service/UserService.hpp"
#include "storage/BTreeUserRepository.hpp"
#include "telemetry.h"

int main() {
    Telemetry telemetry("users-api");
    auto span = telemetry.getTracer()->StartSpan("users-api.startup");

    BTreeUserRepository repository("usuarios.bin");
    UserService service(repository);
    UserController controller(service);

    crow::App<HttpMetricsMiddleware, crow::CORSHandler> app;
    app.get_middleware<HttpMetricsMiddleware>().init(telemetry.getMeter());

    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    controller.registerRoutes(app);

    span->End();
    app.port(18080).multithreaded().run();
}