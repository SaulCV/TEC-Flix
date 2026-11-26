#include "utils/UserValidator.hpp"
#include "models/User.hpp"

bool UserValidator::isValidUsername(const std::string& username) {
    return !username.empty() &&
           username.size() < sizeof(User::username) &&
           username.find_first_of(" \t\n\r/\\") == std::string::npos;
}

bool UserValidator::isValidPassword(const std::string& password) {
    return !password.empty() && password.size() <= 128;
}