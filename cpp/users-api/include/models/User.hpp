#pragma once
#include <cstring>
#include <string>

struct User {
    char username[50];
    char password[64];
    const size_t storage_quota = 1073741824; // 1 GB inmutable

    // Constructor por defecto necesario para la lectura desde el disco
    User() {
        std::memset(username, 0, sizeof(username));
        std::memset(password, 0, sizeof(password));
    }

    // Constructor para inicializar desde la API
    User(const std::string& u, const std::string& p) {
        std::memset(username, 0, sizeof(username));
        std::memset(password, 0, sizeof(password));
        std::strncpy(username, u.c_str(), sizeof(username) - 1);
        std::strncpy(password, p.c_str(), sizeof(password) - 1);
    }


    User& operator=(const User& other) {
        if (this != &other) { // Prevenir auto-asignación
            std::memcpy(username, other.username, sizeof(username));
            std::memcpy(password, other.password, sizeof(password));
        }
        return *this;
    }

    // Operadores requeridos por el Árbol B para comparar y ordenar por 'username'
    bool operator>(const User& other) const { return std::strcmp(username, other.username) > 0; }
    bool operator<(const User& other) const { return std::strcmp(username, other.username) < 0; }
    bool operator==(const User& other) const { return std::strcmp(username, other.username) == 0; }
};