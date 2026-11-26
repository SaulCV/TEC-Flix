#pragma once

#include "models/User.hpp"

#include <string>

// Cliente HTTP para comunicarse con la otra instancia de users-api.
class ReplicationClient {
public:
    explicit ReplicationClient(std::string baseUrl);

    // Envía un usuario a la réplica (POST /internal/replicate). true si la réplica lo aplicó.
    bool sendUser(const User& user);

    // Descarga el archivo de datos del primario (GET /internal/snapshot) y lo guarda en targetPath.
    bool downloadSnapshot(const std::string& targetPath);

private:
    std::string baseUrl_;
};
