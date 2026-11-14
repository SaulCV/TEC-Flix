#include "crow.h"
#include "crow/middlewares/cors.h"
#ifdef DELETE
#undef DELETE
#endif

#include "../../include/models/User.hpp"
#include "../btree/BTree.hpp"
#include <shared_mutex>
#include <mutex>
#include <cstring>

int main() {
    crow::App<crow::CORSHandler> app;
    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    BTree<User, 5> userTree("usuarios.bin");
    std::shared_mutex treeMutex;

    // Health Check (Dashboard V1.0 y Balanceador V2.0)
    CROW_ROUTE(app, "/health").methods("GET"_method)
    ([]() {
        crow::json::wvalue res;
        res["status"] = "healthy";
        res["service"] = "users-api";
        return crow::response(200, res);
    });

    // Registrar Usuario
    CROW_ROUTE(app, "/register").methods("POST"_method)
    ([&userTree, &treeMutex](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || !body.has("username") || !body.has("password")) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }

        std::string username = body["username"].s();
        std::string password = body["password"].s();

        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (userTree.search(query, result)) {
            if (result.active) {
                return crow::response(409, R"({"error": "User already exists"})");
            }
            // Reactivar cuenta si había sido eliminada lógicamente
            User reactivated(username, password);
            userTree.update(reactivated);

            crow::json::wvalue res;
            res["status"] = "success";
            res["quota_bytes"] = reactivated.max_quota_bytes;
            return crow::response(201, res);
        }

        User newUser(username, password);
        userTree.insert(newUser);

        crow::json::wvalue res;
        res["status"] = "success";
        res["quota_bytes"] = newUser.max_quota_bytes;
        return crow::response(201, res);
    });

    // Autenticar Usuario
    CROW_ROUTE(app, "/login").methods("POST"_method)
    ([&userTree, &treeMutex](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || !body.has("username") || !body.has("password")) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }

        std::string username = body["username"].s();
        std::string password = body["password"].s();

        std::shared_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (userTree.search(query, result) && result.active) {
            if (std::string(result.password) == password) {
                crow::json::wvalue res;
                res["status"] = "success";
                res["token"] = "token-temporal-sprint1";
                return crow::response(200, res);
            }
        }

        return crow::response(401, R"({"error": "Unauthorized"})");
    });

    // Consultar Perfil de Usuario
    CROW_ROUTE(app, "/users/<string>").methods("GET"_method)
    ([&userTree, &treeMutex](std::string username) {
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

    // Actualizar Usuario (solo contraseña; la cuota es inmutable)
    CROW_ROUTE(app, "/users/<string>").methods("PUT"_method)
    ([&userTree, &treeMutex](const crow::request& req, std::string username) {
        auto body = crow::json::load(req.body);
        if (!body) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }
        if (body.has("max_quota_bytes") || body.has("storage_quota")) {
            return crow::response(403, R"({"error": "Storage quota cannot be modified"})");
        }
        if (!body.has("password")) {
            return crow::response(400, R"({"error": "Missing password field"})");
        }

        std::string new_password = body["password"].s();
        std::unique_lock<std::shared_mutex> lock(treeMutex);

        User query(username, "");
        User result;
        if (!userTree.search(query, result) || !result.active) {
            return crow::response(404, R"({"error": "User not found"})");
        }

        std::memset(result.password, 0, sizeof(result.password));
        std::strncpy(result.password, new_password.c_str(), sizeof(result.password) - 1);
        userTree.update(result);

        crow::json::wvalue res;
        res["status"] = "success";
        res["message"] = "User updated";
        return crow::response(200, res);
    });

    // Eliminar Usuario (borrado lógico en B-Tree)
    CROW_ROUTE(app, "/users/<string>").methods("DELETE"_method)
    ([&userTree, &treeMutex](std::string username) {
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
    ([&userTree, &treeMutex](std::string username) {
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

    // Actualizar Cuota Consumida (para API de Streaming)
    CROW_ROUTE(app, "/users/<string>/quota").methods("PATCH"_method)
    ([&userTree, &treeMutex](const crow::request& req, std::string username) {
        auto body = crow::json::load(req.body);
        if (!body || !body.has("delta_bytes")) {
            return crow::response(400, R"({"error": "Missing delta_bytes field"})");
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

    app.port(18080).multithreaded().run();
}