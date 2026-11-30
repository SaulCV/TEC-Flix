#include "config/ServerConfig.hpp"

#include <cstdlib>
#include <stdexcept>

namespace {
constexpr int kMinPort = 1;
constexpr int kMaxPort = 65535;

std::string readEnv(const char* name, const std::string& fallback) {
    const char* value = std::getenv(name);
    return (value != nullptr && *value != '\0') ? std::string(value) : fallback;
}
}  // namespace

ServerConfig ServerConfig::fromEnvironment() {
    ServerConfig config;

    const std::string portText = readEnv("USERS_PORT", "");
    if (!portText.empty()) {
        const int port = std::stoi(portText);
        if (port < kMinPort || port > kMaxPort) {
            throw std::invalid_argument("USERS_PORT fuera de rango");
        }
        config.port_ = static_cast<std::uint16_t>(port);
    }

    config.dataFile_ = readEnv("USERS_DATA_FILE", config.dataFile_);

    const std::string role = readEnv("USERS_ROLE", "primary");
    if (role == "primary") {
        config.role_ = ServerRole::Primary;
    } else if (role == "replica") {
        config.role_ = ServerRole::Replica;
    } else {
        throw std::invalid_argument("USERS_ROLE debe ser 'primary' o 'replica'");
    }

    config.replicaUrl_ = readEnv("USERS_REPLICA_URL", "");
    config.primaryUrl_ = readEnv("USERS_PRIMARY_URL", "");
    if (config.isReplica() && config.primaryUrl_.empty()) {
        throw std::invalid_argument("Una réplica necesita USERS_PRIMARY_URL");
    }
    return config;
}
