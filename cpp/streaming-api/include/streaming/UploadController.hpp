#pragma once

#include "streaming/UploadService.hpp"

#include <crow.h>

namespace tecflix::streaming {

/**
 * @brief Registra en Crow los endpoints POST y DELETE de videos DIPT-24.
 *
 * La definición en el encabezado permite registrar el mismo controlador en
 * aplicaciones Crow con y sin middleware, incluyendo los servidores HTTP de
 * integración. La validación y orquestación permanecen en UploadService.
 * Crow ya acumuló req.body antes de invocar el handler; comprobar su
 * Content-Length aquí no limita el buffering. En despliegue se requiere un
 * proxy que limite el cuerpo antes de reenviarlo (DIPT-24, §§6 y 11).
 *
 * @tparam Middlewares Middlewares configurados en la aplicación Crow.
 * @param app Aplicación Crow que recibirá las rutas.
 * @param service Servicio de carga y eliminación compartido por los handlers.
 * @return void. Registra POST /users/<user_id>/videos y
 *         DELETE /users/<user_id>/videos/<video_id>.
 */
template <typename... Middlewares>
void registerUploadRoute(crow::Crow<Middlewares...>& app, UploadService& service) {
    CROW_ROUTE(app, "/users/<string>/videos").methods("POST"_method)
    ([&service](const crow::request& request, std::string userId) {
        UploadRequest uploadRequest;
        uploadRequest.userId = std::move(userId);
        uploadRequest.contentLength = request.get_header_value("Content-Length");
        uploadRequest.contentType = request.get_header_value("Content-Type");
        uploadRequest.body = request.body;

        const UploadResult result = service.upload(uploadRequest);
        crow::json::wvalue body;
        if (result.httpStatus == 201) {
            body["user_id"] = result.userId;
            body["video_id"] = result.videoId;
            body["bytes"] = result.bytes;
            body["filename"] = result.filename;
            body["storage_path"] = result.storagePath;
        } else {
            body["error"] = result.error;
            if (result.httpStatus == 413) {
                body["max_bytes"] = result.maxBytes;
            } else if (result.httpStatus == 403) {
                body["required_bytes"] = result.requiredBytes;
                if (result.hasAvailableBytes) {
                    body["available_bytes"] = result.availableBytes;
                }
            }
        }

        crow::response response(result.httpStatus, body.dump());
        response.set_header("Content-Type", "application/json");
        return response;
    });

    CROW_ROUTE(app, "/users/<string>/videos/<string>").methods("DELETE"_method)
    ([&service](std::string userId, std::string videoId) {
        const DeleteResult result = service.deleteVideo(userId, videoId);
        crow::json::wvalue body;
        if (result.httpStatus == 200) {
            body["status"] = "deleted";
            body["user_id"] = result.userId;
            body["video_id"] = result.videoId;
            body["freed_bytes"] = result.freedBytes;
            body["quota_released"] = result.quotaReleased;
        } else {
            body["error"] = result.error;
        }

        crow::response response(result.httpStatus, body.dump());
        response.set_header("Content-Type", "application/json");
        return response;
    });
}

} // namespace tecflix::streaming