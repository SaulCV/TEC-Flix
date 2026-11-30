#pragma once

#include "streaming/StagingPublisher.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

/**
 * @brief Desenlace de la publicación de un archivo en el almacenamiento (§8).
 *
 * Solo Stored implica éxito; DestinationExists se reserva exclusivamente para
 * "el destino ya existe" (→ 409 video_conflict) y ExclusiveUnavailable/Failure
 * son fallos de publicación (→ 500 storage_failure). Ningún estado implica
 * sobrescritura de contenido preexistente (Sección 8.2 de DIPT-24).
 */
enum class StorageStatus {
    Stored,                ///< Archivo publicado íntegro de forma exclusiva.
    DestinationExists,     ///< El destino ya existe: nada fue tocado (→ 409).
    ExclusiveUnavailable,  ///< Mecanismo exclusivo no disponible (→ 500, no 409).
    Failure,               ///< Fallo de E/S al crear, escribir o verificar (→ 500).
};

/**
 * @brief Resultado de una operación de almacenamiento.
 *
 * Solo Stored significa que el directorio completo fue publicado. Los demás
 * estados distinguen colisión, mecanismo exclusivo no disponible y otros
 * fallos de E/S.
 */
struct StoreResult {
    StorageStatus status{StorageStatus::Failure}; ///< Desenlace clasificado.
    std::string videoId;                          ///< Identificador UUIDv4 del video.
    std::string relativePath;                     ///< Ruta relativa bajo la raíz (§4.2).
    std::filesystem::path directory;              ///< Directorio final <root>/<user>/<video_id>.
    std::string message;                          ///< Detalle diagnóstico del fallo.

    /// true solo cuando el archivo quedó publicado (Stored).
    [[nodiscard]] bool isSuccess() const noexcept {
        return status == StorageStatus::Stored;
    }
};

/**
 * @brief Desenlace de la eliminación de un video almacenado.
 */
enum class RemoveStatus {
    Removed,  ///< Directorio del video eliminado del almacenamiento.
    NotFound, ///< El directorio del video no existía (→ 404).
    Failure,  ///< Identificador inválido o error de E/S al eliminar (→ 500).
};

/**
 * @brief Resultado de eliminar el directorio de un video publicado.
 */
struct RemoveResult {
    RemoveStatus status{RemoveStatus::Failure}; ///< Desenlace clasificado.
    std::uint64_t freedBytes{0};                ///< Tamaño en bytes del archivo source.<ext>.
    std::string message;                        ///< Detalle diagnóstico del fallo.

    /// true solo cuando el directorio del video fue eliminado.
    [[nodiscard]] bool isSuccess() const noexcept {
        return status == RemoveStatus::Removed;
    }
};

/**
 * @brief Almacenamiento de videos por usuario con publicación exclusiva (§8).
 *
 * Esquema: <STREAMING_STORAGE_ROOT>/<user_id>/<video_id>/source<ext>. El
 * identificador de video es un UUIDv4 generado en el servidor con
 * std::random_device/std::mt19937 (nunca lo aporta el cliente, decisión D3) y
 * el nombre en disco source<ext> es estable para futuros consumidores; el
 * filename original solo viaja en la respuesta JSON.
 *
 * La publicación reutiliza StagingPublisher (estrategia aprobada de DIPT-19):
 * staging hermano del destino con nombre único, un único movimiento exclusivo
 * y atómico (MoveFileExW dwFlags = 0 / renameat2 con RENAME_NOREPLACE) y
 * limpieza RAII del staging propio ante cualquier fallo. Jamás se sobrescribe
 * ni se reintenta contra un destino existente (Sección 8.2).
 *
 * La clase no comparte estado mutable entre hilos: cada operación usa sus
 * propias rutas y el generador de identificadores crea su motor por llamada,
 * por lo que es seguro usarla con el servidor multihilo de Crow (§7.3).
 */
class VideoStorage {
public:
    /// Generador de identificadores de video (inyectable para pruebas).
    using VideoIdGenerator = std::function<std::string()>;

    /// Movimiento exclusivo subyacente (inyectable para forzar fallos en pruebas).
    using ExclusiveMoveFunction = std::function<ExclusiveMoveStatus(
        const std::filesystem::path&, const std::filesystem::path&, std::string&)>;

    /**
     * @brief Construye el almacén sobre una raíz de almacenamiento.
     * @param storageRoot Raíz donde se crean los directorios de usuario (§5).
     * @param idGenerator Generador de video_id; vacío → generateVideoId().
     * @param exclusiveMove Movimiento exclusivo; vacío →
     *        StagingPublisher::moveDirectoryExclusively().
     */
    explicit VideoStorage(std::filesystem::path storageRoot,
                          VideoIdGenerator idGenerator = {},
                          ExclusiveMoveFunction exclusiveMove = {});

    /**
     * @brief Genera un identificador de video UUIDv4 (§8.1).
     *
     * Formato 8-4-4-4-12 en minúsculas con el nibble de versión '4' y el de
     * variante en [89ab]. El motor std::mt19937 se crea por llamada a partir
     * de std::random_device, de modo que dos hilos no comparten estado.
     *
     * @return Cadena UUIDv4 de 36 caracteres.
     */
    static std::string generateVideoId();

    /**
     * @brief Directorio de un usuario bajo la raíz.
     * @param userId Identificador ya validado (1–49 chars [A-Za-z0-9_-]).
     * @return Ruta <root>/<user_id>.
     */
    std::filesystem::path userDirectory(std::string_view userId) const;

    /**
     * @brief Directorio final de un video.
     * @param userId Identificador del usuario.
     * @param videoId Identificador UUIDv4 del video.
     * @return Ruta <root>/<user_id>/<video_id>.
     */
    std::filesystem::path videoDirectory(std::string_view userId,
                                         std::string_view videoId) const;

    /**
     * @brief Nombre estable del archivo en disco (§8.1).
     * @param extension Extensión validada con punto inicial, en minúsculas.
     * @return Cadena "source<ext>".
     */
    static std::string sourceFileName(std::string_view extension);

    /**
     * @brief Escribe el archivo en staging y lo publica de forma exclusiva.
     *
     * Flujo (§7.1 pasos 3–5): crea el directorio de usuario bajo demanda,
     * crea un staging hermano con nombre único, escribe source<ext>, verifica
     * que el tamaño escrito coincide con el contenido y ejecuta un único
     * movimiento exclusivo hacia <root>/<user>/<video_id>/. Ante fallos en una
     * ruta normal, el guardián RAII retira únicamente el staging de esta
     * operación y el destino preexistente queda intacto. No se garantiza la
     * limpieza si el proceso termina abruptamente.
     *
     * @param userId Identificador del usuario (validado en la ruta HTTP).
     * @param videoId Identificador del video (aquí se inyecta en pruebas de colisión).
     * @param extension Extensión validada de la whitelist.
     * @param content Bytes exactos del archivo a almacenar.
     * @return Resultado clasificado: Stored, DestinationExists,
     *         ExclusiveUnavailable o Failure.
     */
    StoreResult store(std::string_view userId, std::string_view videoId,
                      std::string_view extension, std::string_view content) const;

    /**
     * @brief Variante que genera el video_id con el generador configurado.
     * @param userId Identificador del usuario.
     * @param extension Extensión validada de la whitelist.
     * @param content Bytes exactos del archivo a almacenar.
     * @return Resultado clasificado; en éxito incluye el video_id generado.
     */
    StoreResult store(std::string_view userId, std::string_view extension,
                      std::string_view content) const;

    /**
     * @brief Elimina el directorio de un video publicado y reporta los bytes liberados.
     *
     * Inspecciona el archivo source<ext> dentro de <root>/<user_id>/<video_id>
     * antes de eliminar el directorio completo (incluidos los segmentos DASH),
     * de modo que la cuota liberada coincida exactamente con los bytes
     * reservados durante la carga.
     *
     * @param userId Identificador del usuario propietario.
     * @param videoId Identificador del video a eliminar.
     * @return Resultado con estado Removed, NotFound o Failure y bytes liberados.
     */
    RemoveResult remove(std::string_view userId, std::string_view videoId) const;

    /**
     * @brief Devuelve la raíz del almacenamiento.
     * @return Referencia constante a la ruta configurada.
     */
    [[nodiscard]] const std::filesystem::path& root() const noexcept {
        return m_storageRoot;
    }

private:
    std::filesystem::path m_storageRoot;
    VideoIdGenerator m_idGenerator;
    ExclusiveMoveFunction m_exclusiveMove;
};

} // namespace tecflix::streaming