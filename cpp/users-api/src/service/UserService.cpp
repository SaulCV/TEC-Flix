#include "service/UserService.hpp"
#include "utils/SHA256.hpp"
#include "utils/UserValidator.hpp"
#include <cstring>
#include <mutex>

UserService::UserService(IUserRepository& repository) : repo_(repository) {}

UserProfile UserService::buildProfile(const User& user) {
    size_t available = user.max_quota_bytes > user.used_bytes
        ? (user.max_quota_bytes - user.used_bytes) : 0;

    UserProfile profile;
    profile.username = std::string(user.username);
    profile.max_quota_bytes = user.max_quota_bytes;
    profile.used_bytes = user.used_bytes;
    profile.available_bytes = available;
    return profile;
}

ServiceResult<RegisterResult> UserService::registerUser(const std::string& username, const std::string& password) {
    if (!UserValidator::isValidUsername(username)) {
        return ServiceResult<RegisterResult>::failure(400, "Username must be 1-49 chars without spaces or slashes");
    }
    if (!UserValidator::isValidPassword(password)) {
        return ServiceResult<RegisterResult>::failure(400, "Password must be 1-128 characters");
    }

    std::string hashedPassword = SHA256::hashPassword(username, password);
    std::unique_lock<std::shared_mutex> lock(mutex_);

    auto existing = repo_.findByUsername(username);
    if (existing.has_value()) {
        if (existing->active) {
            return ServiceResult<RegisterResult>::failure(409, "User already exists");
        }
        User reactivated(username, hashedPassword);
        repo_.update(reactivated);
        return ServiceResult<RegisterResult>::success(RegisterResult{reactivated.max_quota_bytes}, 201);
    }

    User newUser(username, hashedPassword);
    repo_.insert(newUser);
    return ServiceResult<RegisterResult>::success(RegisterResult{newUser.max_quota_bytes}, 201);
}

ServiceResult<LoginResult> UserService::login(const std::string& username, const std::string& password) {
    if (!UserValidator::isValidUsername(username) || password.empty()) {
        return ServiceResult<LoginResult>::failure(401, "Unauthorized");
    }

    std::string hashedPassword = SHA256::hashPassword(username, password);
    std::shared_lock<std::shared_mutex> lock(mutex_);

    auto existing = repo_.findByUsername(username);
    if (existing.has_value() && existing->active && std::string(existing->password) == hashedPassword) {
        return ServiceResult<LoginResult>::success(LoginResult{username, "token-temporal-sprint1"}, 200);
    }

    return ServiceResult<LoginResult>::failure(401, "Unauthorized");
}

ServiceResult<UserProfile> UserService::getProfile(const std::string& username) {
    if (!UserValidator::isValidUsername(username)) {
        return ServiceResult<UserProfile>::failure(404, "User not found");
    }

    std::shared_lock<std::shared_mutex> lock(mutex_);
    auto existing = repo_.findByUsername(username);
    if (!existing.has_value() || !existing->active) {
        return ServiceResult<UserProfile>::failure(404, "User not found");
    }

    return ServiceResult<UserProfile>::success(buildProfile(*existing), 200);
}

ServiceResult<bool> UserService::updatePassword(const std::string& username, const std::string& newPassword) {
    if (!UserValidator::isValidUsername(username)) {
        return ServiceResult<bool>::failure(404, "User not found");
    }
    if (!UserValidator::isValidPassword(newPassword)) {
        return ServiceResult<bool>::failure(400, "Password must be 1-128 characters");
    }

    std::string hashedPassword = SHA256::hashPassword(username, newPassword);
    std::unique_lock<std::shared_mutex> lock(mutex_);

    auto existing = repo_.findByUsername(username);
    if (!existing.has_value() || !existing->active) {
        return ServiceResult<bool>::failure(404, "User not found");
    }

    User updated = *existing;
    std::memset(updated.password, 0, sizeof(updated.password));
    std::strncpy(updated.password, hashedPassword.c_str(), sizeof(updated.password) - 1);
    repo_.update(updated);

    return ServiceResult<bool>::success(true, 200);
}

ServiceResult<bool> UserService::deleteUser(const std::string& username) {
    if (!UserValidator::isValidUsername(username)) {
        return ServiceResult<bool>::failure(404, "User not found");
    }

    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto existing = repo_.findByUsername(username);
    if (!existing.has_value() || !existing->active) {
        return ServiceResult<bool>::failure(404, "User not found");
    }

    User deactivated = *existing;
    deactivated.active = false;
    repo_.update(deactivated);

    return ServiceResult<bool>::success(true, 200);
}

ServiceResult<UserProfile> UserService::getQuota(const std::string& username) {
    return getProfile(username);
}

ServiceResult<UserProfile> UserService::updateQuota(const std::string& username, long long deltaBytes) {
    if (!UserValidator::isValidUsername(username)) {
        return ServiceResult<UserProfile>::failure(404, "User not found");
    }

    std::unique_lock<std::shared_mutex> lock(mutex_);
    auto existing = repo_.findByUsername(username);
    if (!existing.has_value() || !existing->active) {
        return ServiceResult<UserProfile>::failure(404, "User not found");
    }

    User updated = *existing;
    long long newUsed = static_cast<long long>(updated.used_bytes) + deltaBytes;

    if (newUsed > static_cast<long long>(updated.max_quota_bytes)) {
        return ServiceResult<UserProfile>::failure(403, "Storage quota exceeded");
    }

    updated.used_bytes = (newUsed < 0) ? 0 : static_cast<size_t>(newUsed);
    repo_.update(updated);

    return ServiceResult<UserProfile>::success(buildProfile(updated), 200);
}