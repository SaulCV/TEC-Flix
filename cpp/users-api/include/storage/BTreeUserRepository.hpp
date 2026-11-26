#pragma once

#include "btree/BTree.hpp"
#include "storage/IUserRepository.hpp"
#include <string>

class BTreeUserRepository : public IUserRepository {
public:
    explicit BTreeUserRepository(const std::string& filePath = "usuarios.bin");

    std::optional<User> findByUsername(const std::string& username) override;
    void insert(const User& user) override;
    bool update(const User& user) override;

private:
    BTree<User, 5> tree_;
};