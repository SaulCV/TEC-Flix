#include "crow.h"
#include "../../include/models/User.hpp"
#include "../btree/BTree.hpp"

int main() {
    crow::SimpleApp app;
    BTree<User, 5> userTree("usuarios.bin");
    // Endpoint: Registrar Usuario
    CROW_ROUTE(app, "/register").methods(crow::HTTPMethod::POST)
    ([&userTree](const crow::request& req){
        auto body = crow::json::load(req.body);
        if (!body || !body.has("username") || !body.has("password")) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }
        std::string username = body["username"].s();
        std::string password = body["password"].s();
        User query(username, "");
        User result;
        if (userTree.search(query, result)) {
            return crow::response(409, R"({"error": "User already exists"})");
        }
        User newUser(username, password);
        userTree.insert(newUser);
        crow::json::wvalue res;
        res["status"] = "success";
        res["quota_bytes"] = newUser.storage_quota;
        return crow::response(201, res);
    });

    // Endpoint: Autenticar Usuario
    CROW_ROUTE(app, "/login").methods(crow::HTTPMethod::POST)
    ([&userTree](const crow::request& req){
        auto body = crow::json::load(req.body);

        if (!body || !body.has("username") || !body.has("password")) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }

        std::string username = body["username"].s();
        std::string password = body["password"].s();
        User query(username, "");
        User result;
        if (userTree.search(query, result)) {
            if (std::string(result.password) == password) {
                crow::json::wvalue res;
                res["status"] = "success";
                res["token"] = "token-temporal-sprint1";
                return crow::response(200, res);
            }
        }

        return crow::response(401, R"({"error": "Unauthorized"})");
    });
    CROW_ROUTE(app, "/users/<string>/quota").methods(crow::HTTPMethod::GET)
([&userTree](std::string username) {
    User query(username, "");
    User result;

    // Si el usuario existe en el B-Tree
    if (userTree.search(query, result)) {
        long long max_quota_bytes = result.max_quota_bytes;
        long long used_bytes = result.used_bytes;
        long long available_bytes = max_quota_bytes > used_bytes ? (max_quota_bytes - used_bytes) : 0;

        crow::json::wvalue response_json;
        response_json["username"] = username;
        response_json["max_quota_bytes"] = max_quota_bytes;
        response_json["used_bytes"] = used_bytes;
        response_json["available_bytes"] = available_bytes;

        return crow::response(200, response_json);
    }

    // Si el usuario no existe, retornar 404
    return crow::response(404, "Usuario no encontrado");
});

    app.port(18080).multithreaded().run();
}