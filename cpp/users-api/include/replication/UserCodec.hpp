#pragma once

#include "models/User.hpp"

#include <optional>
#include <string>

// Convierte un User a JSON y de vuelta, para enviarlo entre instancias de users-api.
class UserCodec {
public:
    static std::string toJson(const User& user);
    static std::optional<User> fromJson(const std::string& body);
};
