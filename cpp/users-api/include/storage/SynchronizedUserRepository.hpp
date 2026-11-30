#pragma once

#include "storage/IUserRepository.hpp"

#include <mutex>
#include <string>

// Decorador que permite un solo acceso a la vez al repositorio.
// El árbol B usa un único fstream: ni siquiera dos lecturas pueden correr en paralelo
// sin mezclar sus seekg/read. También protege las escrituras que llegan por replicación,
// que no pasan por el bloqueo de UserService.
class SynchronizedUserRepository : public IUserRepository {
public:
    SynchronizedUserRepository(IUserRepository& inner, std::string dataFile);

    std::optional<User> findByUsername(const std::string& username) override;
    void insert(const User& user) override;
    bool update(const User& user) override;

    // Aplica una operación replicada: actualiza si el usuario existe, si no lo inserta.
    void upsert(const User& user);

    // Contenido completo del archivo de datos, leído sin escrituras en curso.
    std::string readSnapshot();

private:
    IUserRepository& inner_;
    std::string dataFile_;
    std::mutex mutex_;
};
