#include "crow.h"
#include "crow/middlewares/cors.h"
#ifdef DELETE
#undef DELETE
#endif

#include "../../include/models/User.hpp"
#include "../../include/utils/SHA256.hpp"
#include "../btree/BTree.hpp"
#include <shared_mutex>
#include <mutex>
#include <cstring>
#include "telemetry.h"
#include "http_metrics_middleware.h"

int main() {
    Telemetry telemetry("users-api");
    auto span = telemetry.getTracer()->StartSpan("users-api.startup");
    crow::App<HttpMetricsMiddleware, crow::CORSHandler> app;
    app.get_middleware<HttpMetricsMiddleware>().init(telemetry.getMeter());
    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    BTree<User, 5> userTree("usuarios.bin");
    std::shared_mutex treeMutex;

    // Validador de username: 1..49 caracteres, sin espacios ni barras que rompan rutas URL
    auto isValidUsername = [](const std::string& u) -> bool {
        return !u.empty() &&
               u.size() < sizeof(User::username) &&
               u.find_first_of(" \t\n\r/\\") == std::string::npos;
    };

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
    ([&userTree, &treeMutex, &isValidUsername](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("username") || body["username"].t() != crow::json::type::String ||
            !body.has("password") || body["password"].t() != crow::json::type::String) {
            return crow::response(400, R"({"error": "Invalid JSON or field types"})");
        }

        std::string username = body["username"].s();
        std::string password = body["password"].s();

        if (!isValidUsername(username)) {
            return crow::response(400, R"({"error": "Username must be 1-49 chars without spaces or slashes"})");
        }
        if (password.empty() || password.size() > 128) {
            return crow::response(400, R"({"error": "Password must be 1-128 characters"})");
        }

        std::string hashedPassword = SHA256::hashPassword(username, password);
        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (userTree.search(query, result)) {
            if (result.active) {
                return crow::response(409, R"({"error": "User already exists"})");
            }
            User reactivated(username, hashedPassword);
            userTree.update(reactivated);

            crow::json::wvalue res;
            res["status"] = "success";
            res["quota_bytes"] = reactivated.max_quota_bytes;
            return crow::response(201, res);
        }

        User newUser(username, hashedPassword);
        userTree.insert(newUser);

        crow::json::wvalue res;
        res["status"] = "success";
        res["quota_bytes"] = newUser.max_quota_bytes;
        return crow::response(201, res);
    });

    // Autenticar Usuario
    CROW_ROUTE(app, "/login").methods("POST"_method)
    ([&userTree, &treeMutex, &isValidUsername](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("username") || body["username"].t() != crow::json::type::String ||
            !body.has("password") || body["password"].t() != crow::json::type::String) {
            return crow::response(400, R"({"error": "Invalid JSON or field types"})");
        }

        std::string username = body["username"].s();
        std::string password = body["password"].s();

        if (!isValidUsername(username) || password.empty()) {
            return crow::response(401, R"({"error": "Unauthorized"})");
        }

        std::string hashedPassword = SHA256::hashPassword(username, password);
        std::shared_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (userTree.search(query, result) && result.active) {
            if (std::string(result.password) == hashedPassword) {
                crow::json::wvalue res;
                res["status"] = "success";
                res["username"] = username;
                res["token"] = "token-temporal-sprint1";
                return crow::response(200, res);
            }
        }

        return crow::response(401, R"({"error": "Unauthorized"})");
    });

    // Consultar Perfil de Usuario
    CROW_ROUTE(app, "/users/<string>").methods("GET"_method)
    ([&userTree, &treeMutex, &isValidUsername](std::string username) {
        if (!isValidUsername(username)) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        std::shared_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        size_t available = result.max_quota_bytes > result.used_bytes
            ? (result.max_quota_bytes - result.used_bytes) : 0;

        crow::json::wvalue res;
        res["username"] = std::string(result.username);
        res["max_quota_bytes"] = result.max_quota_bytes;
        res["used_bytes"] = result.used_bytes;
        res["available_bytes"] = available;
        return crow::response(200, res);
    });

    // Actualizar Usuario
    CROW_ROUTE(app, "/users/<string>").methods("PUT"_method)
    ([&userTree, &treeMutex, &isValidUsername](const crow::request& req, std::string username) {
        if (!isValidUsername(username)) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }
        if (body.has("max_quota_bytes") || body.has("storage_quota")) {
            return crow::response(403, R"({"error": "Storage quota cannot be modified"})");
        }
        if (!body.has("password") || body["password"].t() != crow::json::type::String) {
            return crow::response(400, R"({"error": "Missing or invalid password field"})");
        }

        std::string new_password = body["password"].s();
        if (new_password.empty() || new_password.size() > 128) {
            return crow::response(400, R"({"error": "Password must be 1-128 characters"})");
        }

        std::string hashedPassword = SHA256::hashPassword(username, new_password);
        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        std::memset(result.password, 0, sizeof(result.password));
        std::strncpy(result.password, hashedPassword.c_str(), sizeof(result.password) - 1);
        userTree.update(result);

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "User updated";
        return crow::response(200, res);
    });

    // Eliminar Usuario
    CROW_ROUTE(app, "/users/<string>").methods("DELETE"_method)
    ([&userTree, &treeMutex, &isValidUsername](std::string username) {
        if (!isValidUsername(username)) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        result.active = false;
        userTree.update(result);

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "User deleted";
        return crow::response(200, res);
    });

    // Consultar Cuota de Almacenamiento
    CROW_ROUTE(app, "/users/<string>/quota").methods("GET"_method)
    ([&userTree, &treeMutex, &isValidUsername](std::string username) {
        if (!isValidUsername(username)) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        std::shared_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        size_t available = result.max_quota_bytes > result.used_bytes
            ? (result.max_quota_bytes - result.used_bytes) : 0;

        crow::json::wvalue res;
        res["username"] = username;
        res["max_quota_bytes"] = result.max_quota_bytes;
        res["used_bytes"] = result.used_bytes;
        res["available_bytes"] = available;
        return crow::response(200, res);
    });

    // Actualizar Cuota Consumida
    CROW_ROUTE(app, "/users/<string>/quota").methods("PATCH"_method)
    ([&userTree, &treeMutex, &isValidUsername](const crow::request& req, std::string username) {
        if (!isValidUsername(username)) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("delta_bytes") || body["delta_bytes"].t() != crow::json::type::Number) {
            return crow::response(400, R"({"error": "Missing or invalid delta_bytes field"})");
        }

        long long delta = body["delta_bytes"].i();
        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        long long new_used = static_cast<long long>(result.used_bytes) + delta;

        if (new_used > static_cast<long long>(result.max_quota_bytes)) {
            return crow::response(403, R"({"error": "Storage quota exceeded"})");
        }

        result.used_bytes = (new_used < 0) ? 0 : static_cast<size_t>(new_used);
        userTree.update(result);

        size_t available = result.max_quota_bytes - result.used_bytes;

        crow::json::wvalue res;
        res["status"] = "success";
        res["username"] = username;
        res["max_quota_bytes"] = result.max_quota_bytes;
        res["used_bytes"] = result.used_bytes;
        res["available_bytes"] = available;
        return crow::response(200, res);
    });

    span->End();
    app.port(18080).multithreaded().run();
}