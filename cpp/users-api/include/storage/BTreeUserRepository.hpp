#pragma once

#include "btree/BTree.hpp"
#include "models/User.hpp"
#include "storage/IUserRepository.hpp"

#include <optional>
#include <shared_mutex>
#include <string>
#include <unordered_map>

class BTreeUserRepository : public IUserRepository {
public:
    explicit BTreeUserRepository(const std::string& filePath = "usuarios.bin");

    std::optional<User> findByUsername(const std::string& username) override;
    void insert(const User& user) override;
    bool update(const User& user) override;

private:
    BTree<User, 5> tree_;
    mutable std::shared_mutex mutex_;
    std::unordered_map<std::string, User> cache_;
};