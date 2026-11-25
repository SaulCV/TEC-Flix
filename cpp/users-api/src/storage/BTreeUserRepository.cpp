#include "storage/BTreeUserRepository.hpp"

BTreeUserRepository::BTreeUserRepository(const std::string& filePath)
    : tree_(filePath) {}

std::optional<User> BTreeUserRepository::findByUsername(const std::string& username) {
    User query(username, "");
    User result;
    if (tree_.search(query, result)) {
        return result;
    }
    return std::nullopt;
}

void BTreeUserRepository::insert(const User& user) {
    tree_.insert(user);
}

bool BTreeUserRepository::update(const User& user) {
    return tree_.update(user);
}