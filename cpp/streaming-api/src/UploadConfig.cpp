#include "streaming/UploadConfig.hpp"
#include "streaming/UploadValidator.hpp"

#include <cstdlib>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

namespace {

/**
 * @brief Lee una variable de entorno si existe y no está vacía.
 * @param name Nombre de la variable.
 * @return El valor o std::nullopt si la variable falta o es la cadena vacía.
 */
std::optional<std::string> readEnvironmentVariable(const char* name) {
    const char* value = std::getenv(name);
    if (value == nullptr || value[0] == '\0') {
        return std::nullopt;
    }
    return std::string(value);
}

} // namespace

UploadConfig UploadConfig::withDefaults() {
    return UploadConfig{};
}

UploadConfig UploadConfig::fromEnvironment() {
    UploadConfig config;

    if (const auto rawPort = readEnvironmentVariable("STREAMING_PORT")) {
        const auto parsed = UploadValidator::parseByteCount(*rawPort);
        if (parsed.has_value() && *parsed >= 1 && *parsed <= 65535) {
            config.m_port = static_cast<std::uint16_t>(*parsed);
        }
        // Valor fuera de rango o ilegible: se conserva el puerto por defecto.
    }

    if (const auto rawRoot = readEnvironmentVariable("STREAMING_STORAGE_ROOT")) {
        config.m_storageRoot = std::filesystem::path(*rawRoot);
    }

    if (const auto rawBaseUrl = readEnvironmentVariable("USERS_API_BASE_URL")) {
        config.m_usersApiBaseUrl = *rawBaseUrl;
    }

    if (const auto rawMaxBytes = readEnvironmentVariable("STREAMING_MAX_VIDEO_BYTES")) {
        const auto parsed = UploadValidator::parseByteCount(*rawMaxBytes);
        // El límite debe ser estrictamente positivo: un valor no positivo o
        // ilegible se sustituye por el defecto de 64 MiB (decisión D1).
        if (parsed.has_value() && *parsed > 0) {
            config.m_maxVideoBytes = *parsed;
        }
    }

    if (const auto rawTimeout = readEnvironmentVariable("STREAMING_QUOTA_TIMEOUT_MS")) {
        const auto parsed = UploadValidator::parseByteCount(*rawTimeout);
        if (parsed.has_value() && *parsed > 0 &&
            *parsed <= static_cast<std::uint64_t>(
                           std::numeric_limits<std::chrono::milliseconds::rep>::max())) {
            config.m_quotaTimeout = std::chrono::milliseconds(
                static_cast<std::chrono::milliseconds::rep>(*parsed));
        }
    }

    return config;
}

} // namespace tecflix::streaming
