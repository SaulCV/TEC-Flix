#pragma once

#include "models/UserDTOs.hpp"
#include "storage/IUserRepository.hpp"
#include <shared_mutex>
#include <string>

class UserService {
public:
    explicit UserService(IUserRepository& repository);

    ServiceResult<RegisterResult> registerUser(const std::string& username, const std::string& password);
    ServiceResult<LoginResult> login(const std::string& username, const std::string& password);
    ServiceResult<UserProfile> getProfile(const std::string& username);
    ServiceResult<bool> updatePassword(const std::string& username, const std::string& newPassword);
    ServiceResult<bool> deleteUser(const std::string& username);
    ServiceResult<UserProfile> getQuota(const std::string& username);
    ServiceResult<UserProfile> updateQuota(const std::string& username, long long deltaBytes);

private:
    static UserProfile buildProfile(const User& user);

    IUserRepository& repo_;
    mutable std::shared_mutex mutex_;
};