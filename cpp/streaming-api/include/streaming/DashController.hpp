#pragma once

#include "streaming/DashResourceStore.hpp"
#include <crow.h>

namespace tecflix::streaming {

/**
 * @brief Registra el endpoint HTTP GET de lectura de recursos MPEG-DASH.
 *
 * Los errores de resolución se traducen a JSON sin rutas físicas. Los archivos
 * válidos se delegan al envío estático de Crow después del preflight del store.
 * @tparam Middlewares Middlewares instalados en la aplicación Crow.
 * @param app Aplicación en la que se registra la ruta.
 * @param resourceStore Resolutor compartido de recursos publicados.
 */
template <typename... Middlewares>
void registerDashRoute(crow::Crow<Middlewares...>& app,
                       const DashResourceStore& resourceStore) {
    CROW_ROUTE(app, "/users/<string>/videos/<string>/dash/<string>")
        .methods("GET"_method)([&resourceStore](const crow::request&, std::string userId,
                                                 std::string videoId, std::string fileName) {
            const DashResourceResult result =
                resourceStore.resolve(userId, videoId, fileName);
            if (result.status != DashResourceStatus::Ready) {
                // Mantener mensajes estables para el cliente y no exponer
                // detalles de rutas ni errores nativos del sistema operativo.
                int status = 404;
                const char* error = "resource_not_found";
                if (result.status == DashResourceStatus::Invalid) {
                    status = 400;
                    error = "invalid_resource";
                } else if (result.status == DashResourceStatus::Unavailable) {
                    status = 500;
                    error = "resource_unavailable";
                }
                crow::json::wvalue body;
                body["error"] = error;
                crow::response response(status, body.dump());
                response.set_header("Content-Type", "application/json");
                return response;
            }

            crow::response response;
            // Crow transmite el archivo desde disco y calcula Content-Length;
            // usar la ruta canonicalizada evita copiar el segmento entero a la
            // respuesta. La variante unsafe preserva rutas absolutas de Windows;
            // solo se usa después de validar y canonicalizar el destino.
            response.set_static_file_info_unsafe(result.path.string());
            if (response.code != 200) {
                // La ruta pudo dejar de estar disponible después del preflight.
                // Este fallo aún precede al envío de cabeceras y puede mapearse
                // a 500; fallos posteriores no pueden cambiar la respuesta.
                crow::json::wvalue body;
                body["error"] = "resource_unavailable";
                crow::response unavailable(500, body.dump());
                unavailable.set_header("Content-Type", "application/json");
                return unavailable;
            }
            response.set_header("Content-Type", fileName == "manifest.mpd"
                                                    ? "application/dash+xml"
                                                    : "video/iso.segment");
            return response;
        });
}

} // namespace tecflix::streaming
