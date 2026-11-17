#pragma once

// Middleware de Crow que mide cada petición HTTP atendida por un servicio:
// duración (latencia), método, ruta y código de respuesta (para calcular errores).
// Solo lo deben incluir los servicios que usan Crow.

#include <chrono>
#include <string>

#include "crow.h"
#include "opentelemetry/context/context.h"
#include "opentelemetry/metrics/meter.h"
#include "opentelemetry/metrics/sync_instruments.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/nostd/unique_ptr.h"

class HttpMetricsMiddleware {
public:
    // Datos propios de cada petición (Crow crea uno por petición)
    struct context {
        std::chrono::steady_clock::time_point start;
    };

    // Debe llamarse una vez al arrancar el servicio, antes de app.run()
    void init(const opentelemetry::nostd::shared_ptr<opentelemetry::metrics::Meter>& meter) {
        duration_ = meter->CreateDoubleHistogram(
            "http.server.request.duration", "Duración de las peticiones HTTP atendidas", "ms");
    }

    void before_handle(crow::request& /*req*/, crow::response& /*res*/, context& ctx) {
        ctx.start = std::chrono::steady_clock::now();
    }

    void after_handle(crow::request& req, crow::response& res, context& ctx) {
        if (!duration_) {
            return;
        }
        const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - ctx.start;
        const std::string method = crow::method_name(req.method);
        const std::string route = routeOf(req.url);

        duration_->Record(elapsed.count(),
                          {{"http.request.method", method},
                           {"http.route", route},
                           {"http.response.status_code", res.code}},
                          opentelemetry::context::Context{});
    }

private:
    // Agrupa las rutas por su primer segmento para no crear una serie por cada usuario o video:
    // "/users/ana/quota" -> "/users/*", "/health" -> "/health"
    static std::string routeOf(const std::string& url) {
        const std::string path = url.substr(0, url.find('?'));
        const auto secondSlash = path.find('/', 1);
        return secondSlash == std::string::npos ? path : path.substr(0, secondSlash) + "/*";
    }

    opentelemetry::nostd::unique_ptr<opentelemetry::metrics::Histogram<double>> duration_;
};