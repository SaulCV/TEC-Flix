#pragma once

#include "models/User.hpp"
#include <optional>
#include <string>

class IUserRepository {
public:
    virtual ~IUserRepository() = default;

    virtual std::optional<User> findByUsername(const std::string& username) = 0;
    virtual void insert(const User& user) = 0;
    virtual bool update(const User& user) = 0;
};