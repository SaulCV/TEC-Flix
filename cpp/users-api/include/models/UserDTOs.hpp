#pragma once

#include <cstddef>
#include <optional>
#include <string>

struct RegisterResult {
    size_t quota_bytes = 0;
};

struct LoginResult {
    std::string username;
    std::string token;
};

struct UserProfile {
    std::string username;
    size_t max_quota_bytes = 0;
    size_t used_bytes = 0;
    size_t available_bytes = 0;
};

template <typename T>
struct ServiceResult {
    int status_code = 200;
    std::optional<T> data;
    std::string error;

    bool ok() const { return status_code >= 200 && status_code < 300; }

    static ServiceResult<T> success(T value, int code = 200) {
        return ServiceResult<T>{code, std::move(value), ""};
    }

    static ServiceResult<T> failure(int code, std::string msg) {
        return ServiceResult<T>{code, std::nullopt, std::move(msg)};
    }
};