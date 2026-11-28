#pragma once

#include "streaming/DashResourceStore.hpp"
#include <crow.h>

namespace tecflix::streaming {

/** Registra el endpoint HTTP de lectura de recursos MPEG-DASH. */
template <typename... Middlewares>
void registerDashRoute(crow::Crow<Middlewares...>& app,
                       const DashResourceStore& resourceStore) {
    CROW_ROUTE(app, "/users/<string>/videos/<string>/dash/<string>")
        .methods("GET"_method)([&resourceStore](const crow::request&, std::string userId,
                                                 std::string videoId, std::string fileName) {
            const DashResourceResult result =
                resourceStore.resolve(userId, videoId, fileName);
            if (result.status != DashResourceStatus::Ready) {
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
            // La ruta ya fue validada y canonicalizada bajo el almacenamiento
            // permitido; la variante unsafe evita que Crow altere una ruta
            // absoluta válida (por ejemplo, la unidad de Windows).
            response.set_static_file_info_unsafe(result.path.string());
            if (response.code != 200) {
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
