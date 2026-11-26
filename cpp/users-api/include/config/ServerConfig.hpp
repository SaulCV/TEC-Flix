#pragma once

#include <cstdint>
#include <string>

enum class ServerRole { Primary, Replica };

// Configuración de users-api leída de variables de entorno.
// Sin variables definidas funciona igual que la V1.0: primario, puerto 18080, usuarios.bin.
class ServerConfig {
public:
    static ServerConfig fromEnvironment();

    std::uint16_t port() const { return port_; }
    const std::string& dataFile() const { return dataFile_; }
    ServerRole role() const { return role_; }
    bool isReplica() const { return role_ == ServerRole::Replica; }
    const std::string& replicaUrl() const { return replicaUrl_; }
    const std::string& primaryUrl() const { return primaryUrl_; }

private:
    std::uint16_t port_ = 18080;
    std::string dataFile_ = "usuarios.bin";
    ServerRole role_ = ServerRole::Primary;
    std::string replicaUrl_;
    std::string primaryUrl_;
};
