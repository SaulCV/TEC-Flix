#include "replication/UserCodec.hpp"

#include "crow/json.h"

#include <cstdint>
#include <exception>

namespace {
const char* const kFields[] = {"username", "password", "max_quota_bytes", "used_bytes", "active"};
}  // namespace

std::string UserCodec::toJson(const User& user) {
    crow::json::wvalue json;
    json["username"] = std::string(user.username);
    json["password"] = std::string(user.password);
    json["max_quota_bytes"] = static_cast<std::uint64_t>(user.max_quota_bytes);
    json["used_bytes"] = static_cast<std::uint64_t>(user.used_bytes);
    json["active"] = user.active;
    return json.dump();
}

std::optional<User> UserCodec::fromJson(const std::string& body) {
    const auto json = crow::json::load(body);
    if (!json || json.t() != crow::json::type::Object) {
        return std::nullopt;
    }
    for (const char* field : kFields) {
        if (!json.has(field)) {
            return std::nullopt;
        }
    }
    try {
        const std::string username = json["username"].s();
        const std::string password = json["password"].s();
        if (username.empty() || username.size() >= sizeof(User::username) ||
            password.size() >= sizeof(User::password)) {
            return std::nullopt;
        }
        User user(username, password);
        user.max_quota_bytes = static_cast<size_t>(json["max_quota_bytes"].u());
        user.used_bytes = static_cast<size_t>(json["used_bytes"].u());
        user.active = json["active"].b();
        return user;
    } catch (const std::exception&) {
        return std::nullopt;  // un campo con el tipo equivocado
    }
}
