#include "api/UserController.hpp"
#include <string>

namespace {
crow::response errorResponse(int status, const std::string& message) {
    crow::json::wvalue err;
    err["error"] = message;
    return crow::response(status, err);
}

crow::json::wvalue profileToJson(const UserProfile& profile) {
    crow::json::wvalue res;
    res["username"] = profile.username;
    res["max_quota_bytes"] = profile.max_quota_bytes;
    res["used_bytes"] = profile.used_bytes;
    res["available_bytes"] = profile.available_bytes;
    return res;
}
} // namespace

UserController::UserController(UserService& service) : service_(service) {}

void UserController::registerRoutes(crow::App<HttpMetricsMiddleware, crow::CORSHandler>& app) {
    // Health Check
    CROW_ROUTE(app, "/health").methods("GET"_method)
    ([]() {
        crow::json::wvalue res;
        res["status"] = "healthy";
        res["service"] = "users-api";
        return crow::response(200, res);
    });

    // Registrar Usuario
    CROW_ROUTE(app, "/register").methods("POST"_method)
    ([this](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("username") || body["username"].t() != crow::json::type::String ||
            !body.has("password") || body["password"].t() != crow::json::type::String) {
            return errorResponse(400, "Invalid JSON or field types");
        }

        auto result = service_.registerUser(body["username"].s(), body["password"].s());
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["quota_bytes"] = result.data->quota_bytes;
        return crow::response(result.status_code, res);
    });

    // Autenticar Usuario
    CROW_ROUTE(app, "/login").methods("POST"_method)
    ([this](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("username") || body["username"].t() != crow::json::type::String ||
            !body.has("password") || body["password"].t() != crow::json::type::String) {
            return errorResponse(400, "Invalid JSON or field types");
        }

        auto result = service_.login(body["username"].s(), body["password"].s());
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["username"] = result.data->username;
        res["token"] = result.data->token;
        return crow::response(200, res);
    });

    // Consultar Perfil de Usuario
    CROW_ROUTE(app, "/users/<string>").methods("GET"_method)
    ([this](std::string username) {
        auto result = service_.getProfile(username);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }
        return crow::response(200, profileToJson(*result.data));
    });

    // Actualizar Usuario
    CROW_ROUTE(app, "/users/<string>").methods("PUT"_method)
    ([this](const crow::request& req, std::string username) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object) {
            return errorResponse(400, "Invalid JSON");
        }
        if (body.has("max_quota_bytes") || body.has("storage_quota")) {
            return errorResponse(403, "Storage quota cannot be modified");
        }
        if (!body.has("password") || body["password"].t() != crow::json::type::String) {
            return errorResponse(400, "Missing or invalid password field");
        }

        auto result = service_.updatePassword(username, body["password"].s());
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "User updated";
        return crow::response(200, res);
    });

    // Eliminar Usuario
    CROW_ROUTE(app, "/users/<string>").methods("DELETE"_method)
    ([this](std::string username) {
        auto result = service_.deleteUser(username);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "User deleted";
        return crow::response(200, res);
    });

    // Consultar Cuota de Almacenamiento
    CROW_ROUTE(app, "/users/<string>/quota").methods("GET"_method)
    ([this](std::string username) {
        auto result = service_.getQuota(username);
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }
        return crow::response(200, profileToJson(*result.data));
    });

    // Actualizar Cuota Consumida
    CROW_ROUTE(app, "/users/<string>/quota").methods("PATCH"_method)
    ([this](const crow::request& req, std::string username) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("delta_bytes") || body["delta_bytes"].t() != crow::json::type::Number) {
            return errorResponse(400, "Missing or invalid delta_bytes field");
        }

        auto result = service_.updateQuota(username, body["delta_bytes"].i());
        if (!result.ok()) {
            return errorResponse(result.status_code, result.error);
        }

        crow::json::wvalue res = profileToJson(*result.data);
        res["status"] = "success";
        return crow::response(200, res);
    });
}