#pragma once

#include "replication/ReplicationClient.hpp"
#include "storage/IUserRepository.hpp"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

// Decorador del primario: guarda en el repositorio interno y envía cada cambio a la réplica
// en segundo plano (replicación asíncrona). Un único hilo envía los cambios en orden.
// Si la réplica no responde, se reintenta y luego se descarta: la réplica se pone al día
// descargando el archivo completo del primario cuando vuelve a arrancar.
class ReplicatingUserRepository : public IUserRepository {
public:
    ReplicatingUserRepository(IUserRepository& inner, ReplicationClient& client);
    ~ReplicatingUserRepository() override;

    ReplicatingUserRepository(const ReplicatingUserRepository&) = delete;
    ReplicatingUserRepository& operator=(const ReplicatingUserRepository&) = delete;

    std::optional<User> findByUsername(const std::string& username) override;
    void insert(const User& user) override;
    bool update(const User& user) override;

private:
    void enqueue(const User& user);
    void sendPending();

    IUserRepository& inner_;
    ReplicationClient& client_;
    std::deque<User> pending_;
    std::mutex mutex_;
    std::condition_variable wakeUp_;
    bool stopping_ = false;
    std::thread worker_;  // se declara al final: arranca cuando todo lo anterior ya existe
};
