#pragma once

#include <string>

class UserValidator {
public:
    static bool isValidUsername(const std::string& username);
    static bool isValidPassword(const std::string& password);
};