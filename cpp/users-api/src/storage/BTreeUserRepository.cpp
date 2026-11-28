#include "storage/BTreeUserRepository.hpp"
#include <mutex>

BTreeUserRepository::BTreeUserRepository(const std::string& filePath)
    : tree_(filePath) {}

std::optional<User> BTreeUserRepository::findByUsername(const std::string& username) {
    // 1. Camino rápido concurrente (múltiples hilos leen de RAM sin bloquearse)
    {
        std::shared_lock<std::shared_mutex> readLock(mutex_);
        auto it = cache_.find(username);
        if (it != cache_.end()) {
            return it->second;
        }
    }

    // 2. Cache miss: bloqueo exclusivo para leer del B-Tree en disco y poblar caché
    std::unique_lock<std::shared_mutex> writeLock(mutex_);
    auto it = cache_.find(username);
    if (it != cache_.end()) {
        return it->second;
    }

    User query(username, "");
    User result;
    if (tree_.search(query, result)) {
        cache_[username] = result;
        return result;
    }
    return std::nullopt;
}

void BTreeUserRepository::insert(const User& user) {
    std::unique_lock<std::shared_mutex> writeLock(mutex_);
    tree_.insert(user);
    cache_[std::string(user.username)] = user;
}

bool BTreeUserRepository::update(const User& user) {
    std::unique_lock<std::shared_mutex> writeLock(mutex_);
    bool updated = tree_.update(user);
    if (updated) {
        cache_[std::string(user.username)] = user;
    }
    return updated;
}