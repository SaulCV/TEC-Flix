#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>

namespace tecflix::streaming {

/**
 * @brief Configuración operativa del endpoint de carga de video (DIPT-24).
 *
 * Los valores se leen de variables de entorno con los valores por defecto de
 * la Sección 5 de DIPT-24. Las variables numéricas ausentes, vacías o inválidas
 * (no numéricas, fuera de rango o no positivas) conservan el valor por defecto;
 * la ruta de almacenamiento y la URL base se aceptan como texto. No existen
 * credenciales ni valores incrustados.
 *
 * Variables soportadas:
 * - STREAMING_PORT (por defecto 18082): puerto del servidor Crow.
 * - STREAMING_STORAGE_ROOT (por defecto "storage"): raíz del almacenamiento.
 * - USERS_API_BASE_URL (por defecto "http://localhost:18080"): base de users-api.
 * - STREAMING_MAX_VIDEO_BYTES (por defecto 67108864 = 64 MiB): límite D1.
 * - STREAMING_QUOTA_TIMEOUT_MS (por defecto 5000): deadline del cliente de cuota.
 */
class UploadConfig {
public:
    /// Puerto por defecto del servidor de streaming-api (Sección 5).
    static constexpr std::uint16_t kDefaultPort = 18082;

    /// Raíz por defecto del almacenamiento de videos (ruta relativa).
    static constexpr const char* kDefaultStorageRoot = "storage";

    /// Base por defecto de users-api (verificado en el código de users-api).
    static constexpr const char* kDefaultUsersApiBaseUrl = "http://localhost:18080";

    /// Límite D1 por defecto: 64 MiB medidos en bytes de archivo.
    static constexpr std::uint64_t kDefaultMaxVideoBytes = 64ULL * 1024ULL * 1024ULL;

    /// Deadline por defecto (ms) del cliente de cuota contra users-api.
    static constexpr int kDefaultQuotaTimeoutMs = 5000;

    /**
     * @brief Construye la configuración leyendo las variables de entorno.
     * @return Instancia con valores de entorno o, en su defecto, los valores
     *         por defecto documentados.
     */
    static UploadConfig fromEnvironment();

    /**
     * @brief Construye una configuración con todos los valores por defecto.
     * @return Instancia sin leer el entorno (útil en pruebas).
     */
    static UploadConfig withDefaults();

    /** @brief Puerto TCP del servidor Crow.
     * @return Puerto configurado.
     */
    [[nodiscard]] std::uint16_t port() const noexcept { return m_port; }

    /** @brief Raíz del almacenamiento de videos.
     * @return Ruta raíz configurada.
     */
    [[nodiscard]] const std::filesystem::path& storageRoot() const noexcept {
        return m_storageRoot;
    }

    /** @brief Base de users-api (solo se soporta esquema http://).
     * @return URL base configurada.
     */
    [[nodiscard]] const std::string& usersApiBaseUrl() const noexcept {
        return m_usersApiBaseUrl;
    }

    /** @brief Límite máximo de bytes del archivo aceptado (reglas 2 y 6 de §6).
     * @return Límite configurado en bytes.
     */
    [[nodiscard]] std::uint64_t maxVideoBytes() const noexcept { return m_maxVideoBytes; }

    /** @brief Deadline del cliente de cuota contra users-api.
     * @return Tiempo máximo configurado para una solicitud.
     */
    [[nodiscard]] std::chrono::milliseconds quotaTimeout() const noexcept {
        return m_quotaTimeout;
    }

private:
    std::uint16_t m_port{kDefaultPort};
    std::filesystem::path m_storageRoot{kDefaultStorageRoot};
    std::string m_usersApiBaseUrl{kDefaultUsersApiBaseUrl};
    std::uint64_t m_maxVideoBytes{kDefaultMaxVideoBytes};
    std::chrono::milliseconds m_quotaTimeout{kDefaultQuotaTimeoutMs};
};

} // namespace tecflix::streaming
