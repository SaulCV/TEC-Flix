#include "replication/ReplicatingUserRepository.hpp"

#include <chrono>
#include <cstddef>
#include <iostream>

namespace {
constexpr int kMaxAttempts = 3;
constexpr std::chrono::milliseconds kRetryDelay{500};
constexpr std::size_t kMaxPending = 10000;
}  // namespace

ReplicatingUserRepository::ReplicatingUserRepository(IUserRepository& inner, ReplicationClient& client)
    : inner_(inner), client_(client), worker_(&ReplicatingUserRepository::sendPending, this) {}

ReplicatingUserRepository::~ReplicatingUserRepository() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wakeUp_.notify_one();
    worker_.join();
}

std::optional<User> ReplicatingUserRepository::findByUsername(const std::string& username) {
    return inner_.findByUsername(username);
}

void ReplicatingUserRepository::insert(const User& user) {
    inner_.insert(user);
    enqueue(user);
}

bool ReplicatingUserRepository::update(const User& user) {
    const bool updated = inner_.update(user);
    if (updated) {
        enqueue(user);
    }
    return updated;
}

void ReplicatingUserRepository::enqueue(const User& user) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (pending_.size() >= kMaxPending) {
            std::cerr << "[replicacion] Cola llena; se descarta el cambio más antiguo\n";
            pending_.pop_front();
        }
        pending_.push_back(user);
    }
    wakeUp_.notify_one();
}

void ReplicatingUserRepository::sendPending() {
    for (;;) {
        User user;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wakeUp_.wait(lock, [this] { return stopping_ || !pending_.empty(); });
            if (pending_.empty()) {
                return;  // se pidió detener y no queda nada por enviar
            }
            user = pending_.front();
            pending_.pop_front();
        }

        bool sent = false;
        for (int attempt = 1; attempt <= kMaxAttempts && !sent; ++attempt) {
            sent = client_.sendUser(user);
            if (!sent && attempt < kMaxAttempts) {
                std::this_thread::sleep_for(kRetryDelay);
            }
        }
        if (!sent) {
            std::cerr << "[replicacion] No se pudo replicar el usuario '" << user.username
                      << "'; la réplica se pondrá al día al reiniciar\n";
        }
    }
}
