#include "storage/SynchronizedUserRepository.hpp"

#include <fstream>
#include <iterator>
#include <stdexcept>
#include <utility>

SynchronizedUserRepository::SynchronizedUserRepository(IUserRepository& inner, std::string dataFile)
    : inner_(inner), dataFile_(std::move(dataFile)) {}

std::optional<User> SynchronizedUserRepository::findByUsername(const std::string& username) {
    std::lock_guard<std::mutex> lock(mutex_);
    return inner_.findByUsername(username);
}

void SynchronizedUserRepository::insert(const User& user) {
    std::lock_guard<std::mutex> lock(mutex_);
    inner_.insert(user);
}

bool SynchronizedUserRepository::update(const User& user) {
    std::lock_guard<std::mutex> lock(mutex_);
    return inner_.update(user);
}

void SynchronizedUserRepository::upsert(const User& user) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (inner_.findByUsername(user.username).has_value()) {
        inner_.update(user);
    } else {
        inner_.insert(user);
    }
}

std::string SynchronizedUserRepository::readSnapshot() {
    std::lock_guard<std::mutex> lock(mutex_);
    std::ifstream file(dataFile_, std::ios::binary);
    if (!file) {
        throw std::runtime_error("No se pudo abrir " + dataFile_);
    }
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}
