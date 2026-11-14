#pragma once
#include <cstring>
#include <string>

struct User {
    static constexpr size_t storage_quota = 1073741824; // 1 GB inmutable

    char username[50];
    char password[65]; 
    size_t max_quota_bytes;
    size_t used_bytes;
    bool active;

    User() : max_quota_bytes(storage_quota), used_bytes(0), active(true) {
        std::memset(username, 0, sizeof(username));
        std::memset(password, 0, sizeof(password));
    }

    User(const std::string& u, const std::string& p)
        : max_quota_bytes(storage_quota), used_bytes(0), active(true) {
        std::memset(username, 0, sizeof(username));
        std::memset(password, 0, sizeof(password));
        std::strncpy(username, u.c_str(), sizeof(username) - 1);
        std::strncpy(password, p.c_str(), sizeof(password) - 1);
    }

    User& operator=(const User& other) {
        if (this != &other) {
            std::memcpy(username, other.username, sizeof(username));
            std::memcpy(password, other.password, sizeof(password));
            max_quota_bytes = other.max_quota_bytes;
            used_bytes = other.used_bytes;
            active = other.active;
        }
        return *this;
    }

    bool operator>(const User& other) const { return std::strcmp(username, other.username) > 0; }
    bool operator<(const User& other) const { return std::strcmp(username, other.username) < 0; }
    bool operator==(const User& other) const { return std::strcmp(username, other.username) == 0; }
};