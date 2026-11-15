#include "MetadataController.hpp"
#include <string>

namespace {
crow::json::wvalue videoToJson(const Video& v) {
    crow::json::wvalue res;
    res["id"] = v.id;
    res["titulo"] = v.titulo;
    res["autor"] = v.autor;
    res["duracion"] = v.duracion;
    res["fecha_carga"] = v.fecha_carga;
    res["tema"] = v.tema;
    res["estado_acceso"] = v.estado_acceso;
    if (v.url_stream.has_value()) {
        res["url_stream"] = *v.url_stream;
    }

    crow::json::wvalue::list tagsList;
    for (const auto& tag : v.etiquetas) {
        tagsList.push_back(tag);
    }
    res["etiquetas"] = std::move(tagsList);
    return res;
}

crow::response errorResponse(int status, const std::string& message) {
    crow::json::wvalue err;
    err["error"] = message;
    return crow::response(status, err);
}
} // namespace

MetadataController::MetadataController(MetadataService& service) : service_(service) {}

void MetadataController::registerRoutes(crow::App<crow::CORSHandler>& app) {
    // 1. Health Check
    CROW_ROUTE(app, "/health").methods("GET"_method)
    ([this]() {
        auto result = service_.checkHealth();
        if (!result.ok()) {
            crow::json::wvalue res;
            res["status"] = "unhealthy";
            res["error"] = result.error;
            return crow::response(result.status_code, res);
        }
        crow::json::wvalue res;
        res["status"] = "healthy";
        res["service"] = "metadata-api";
        return crow::response(200, res);
    });

    // 2. Listar catálogo paginado
    CROW_ROUTE(app, "/videos").methods("GET"_method)
    ([this](const crow::request& req) {
        const char* userParam = req.url_params.get("user");
        const char* pageParam = req.url_params.get("page");
        const char* limitParam = req.url_params.get("limit");
        const char* sortByParam = req.url_params.get("sortBy");
        const char* orderParam = req.url_params.get("order");

        int page = 1;
        int limit = 10;
        try {
            if (pageParam) page = std::stoi(pageParam);
            if (limitParam) limit = std::stoi(limitParam);
        } catch (...) {
            return errorResponse(400, "Invalid page or limit parameter");
        }

        std::string user = userParam ? std::string(userParam) : "";
        std::string sortBy = sortByParam ? std::string(sortByParam) : "fecha_carga";
        std::string order = orderParam ? std::string(orderParam) : "desc";

        auto result = service_.getCatalog(user, page, limit, sortBy, order);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue::list videosList;
        for (const auto& v : result.data->videos) {
            videosList.push_back(videoToJson(v));
        }

        crow::json::wvalue res;
        res["page"] = result.data->page;
        res["limit"] = result.data->limit;
        res["total"] = result.data->total;
        res["total_pages"] = result.data->total_pages;
        res["videos"] = std::move(videosList);
        return crow::response(200, res);
    });

    // 3. Consultar video específico
    CROW_ROUTE(app, "/videos/<string>").methods("GET"_method)
    ([this](std::string videoId) {
        auto result = service_.getVideoById(videoId);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }
        return crow::response(200, videoToJson(*result.data));
    });

    // 4. Crear metadata
    CROW_ROUTE(app, "/videos").methods("POST"_method)
    ([this](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("titulo") || body["titulo"].t() != crow::json::type::String ||
            !body.has("autor") || body["autor"].t() != crow::json::type::String ||
            !body.has("duracion") || body["duracion"].t() != crow::json::type::Number ||
            !body.has("tema") || body["tema"].t() != crow::json::type::String ||
            !body.has("estado_acceso") || body["estado_acceso"].t() != crow::json::type::String) {
            return errorResponse(400, "Missing or invalid required fields");
        }

        CreateVideoInput input;
        input.titulo = body["titulo"].s();
        input.autor = body["autor"].s();
        input.duracion = static_cast<int>(body["duracion"].i());
        input.tema = body["tema"].s();
        input.estado_acceso = body["estado_acceso"].s();

        if (body.has("etiquetas")) {
            if (body["etiquetas"].t() != crow::json::type::List) {
                return errorResponse(400, "etiquetas must be an array of strings");
            }
            for (const auto& tag : body["etiquetas"]) {
                if (tag.t() != crow::json::type::String) {
                    return errorResponse(400, "All etiquetas must be strings");
                }
                input.etiquetas.emplace_back(tag.s());
            }
        }

        if (body.has("url_stream")) {
            if (body["url_stream"].t() != crow::json::type::String) {
                return errorResponse(400, "url_stream must be a string");
            }
            input.url_stream = std::string(body["url_stream"].s());
        }

        auto result = service_.createVideo(std::move(input));
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["id"] = *result.data;
        return crow::response(201, res);
    });

    // 5. Editar metadata
    CROW_ROUTE(app, "/videos/<string>").methods("PUT"_method, "PATCH"_method)
    ([this](const crow::request& req, std::string videoId) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object) {
            return errorResponse(400, "Invalid JSON");
        }

        UpdateVideoInput input;
        if (body.has("titulo")) {
            if (body["titulo"].t() != crow::json::type::String) return errorResponse(400, "Invalid titulo");
            input.titulo = std::string(body["titulo"].s());
        }
        if (body.has("tema")) {
            if (body["tema"].t() != crow::json::type::String) return errorResponse(400, "Invalid tema");
            input.tema = std::string(body["tema"].s());
        }
        if (body.has("estado_acceso")) {
            if (body["estado_acceso"].t() != crow::json::type::String) return errorResponse(400, "Invalid estado_acceso");
            input.estado_acceso = std::string(body["estado_acceso"].s());
        }
        if (body.has("url_stream")) {
            if (body["url_stream"].t() != crow::json::type::String) return errorResponse(400, "Invalid url_stream");
            input.url_stream = std::string(body["url_stream"].s());
        }
        if (body.has("etiquetas")) {
            if (body["etiquetas"].t() != crow::json::type::List) return errorResponse(400, "etiquetas must be an array");
            std::vector<std::string> tags;
            for (const auto& tag : body["etiquetas"]) {
                if (tag.t() != crow::json::type::String) return errorResponse(400, "All etiquetas must be strings");
                tags.emplace_back(tag.s());
            }
            input.etiquetas = std::move(tags);
        }

        auto result = service_.updateVideo(videoId, std::move(input));
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "Metadata updated";
        return crow::response(200, res);
    });

    // 6. Eliminar metadata
    CROW_ROUTE(app, "/videos/<string>").methods("DELETE"_method)
    ([this](std::string videoId) {
        auto result = service_.deleteVideo(videoId);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "Metadata deleted";
        return crow::response(200, res);
    });
}