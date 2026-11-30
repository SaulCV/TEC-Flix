#include "streaming/VideoStorage.hpp"

#include "streaming/UploadValidator.hpp"

#include <cctype>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace tecflix::streaming {

namespace {

/**
 * @brief Retira un directorio de usuario solo si esta llamada lo creó.
 *
 * remove() elimina únicamente directorios vacíos, así que contenido ajeno o
 * publicado impide borrarlo. release() transfiere la conservación al resultado
 * exitoso de la publicación.
 */
class EmptyDirectoryGuard final {
public:
    EmptyDirectoryGuard(std::filesystem::path directory, bool ownsDirectory)
        : m_directory(std::move(directory)), m_ownsDirectory(ownsDirectory) {
    }

    ~EmptyDirectoryGuard() {
        if (m_ownsDirectory) {
            std::error_code ignored;
            std::filesystem::remove(m_directory, ignored);
        }
    }

    void release() noexcept {
        m_ownsDirectory = false;
    }

private:
    std::filesystem::path m_directory;
    bool m_ownsDirectory;
};

/**
 * @brief Comprueba que una extensión sea segura para construir un nombre de archivo.
 *
 * Debe comenzar por punto, tener al menos un carácter tras él y contener solo
 * letras o dígitos: así no puede introducir separadores de ruta ("..", "/",
 * "\\") ni otros caracteres especiales. El valor llega ya extraído y en
 * minúsculas desde UploadValidator; esta es una defensa en profundidad, no la
 * validación de la whitelist (regla 5 de §6).
 *
 * @param extension Extensión candidata con punto inicial.
 * @return true si es segura para componer source<ext>.
 */
bool isSafeExtension(std::string_view extension) noexcept {
    if (extension.size() < 2 || extension.front() != '.') {
        return false;
    }
    for (const unsigned char character : extension.substr(1)) {
        const bool alphanumeric =
            (character >= 'A' && character <= 'Z') ||
            (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9');
        if (!alphanumeric) {
            return false;
        }
    }
    return true;
}

} // namespace

VideoStorage::VideoStorage(std::filesystem::path storageRoot,
                           VideoIdGenerator idGenerator,
                           ExclusiveMoveFunction exclusiveMove)
    : m_storageRoot(std::move(storageRoot)),
      m_idGenerator(idGenerator ? std::move(idGenerator)
                                : VideoIdGenerator(&VideoStorage::generateVideoId)),
      m_exclusiveMove(exclusiveMove ? std::move(exclusiveMove)
                                    : ExclusiveMoveFunction(
                                          &StagingPublisher::moveDirectoryExclusively)) {
}

std::string VideoStorage::generateVideoId() {
    std::random_device device;
    std::mt19937 generator(device());
    std::uniform_int_distribution<int> digit(0, 15);
    std::uniform_int_distribution<int> variantDigit(8, 11);
    constexpr char kHexDigits[] = "0123456789abcdef";

    std::string uuid;
    uuid.reserve(36);
    for (int position = 0; position < 32; ++position) {
        if (position == 12) {
            // Nibble de versión 4 (RFC 4122).
            uuid.push_back('4');
        } else if (position == 16) {
            // Nibble de variante en {8, 9, a, b} (RFC 4122).
            uuid.push_back(kHexDigits[variantDigit(generator)]);
        } else {
            uuid.push_back(kHexDigits[digit(generator)]);
        }
        if (position == 7 || position == 11 || position == 15 || position == 19) {
            uuid.push_back('-');
        }
    }
    return uuid;
}

std::filesystem::path VideoStorage::userDirectory(std::string_view userId) const {
    return m_storageRoot / std::string(userId);
}

std::filesystem::path VideoStorage::videoDirectory(std::string_view userId,
                                                   std::string_view videoId) const {
    return userDirectory(userId) / std::string(videoId);
}

std::string VideoStorage::sourceFileName(std::string_view extension) {
    return "source" + std::string(extension);
}

StoreResult VideoStorage::store(std::string_view userId, std::string_view videoId,
                                std::string_view extension,
                                std::string_view content) const {
    StoreResult result;
    result.videoId = std::string(videoId);

    // Defensa en profundidad: aunque la ruta HTTP ya validó el user_id y la
    // extensión, jamás se concatenan componentes con separadores de ruta.
    if (!UploadValidator::isValidUserId(userId) ||
        !UploadValidator::isValidUserId(videoId) || !isSafeExtension(extension)) {
        result.status = StorageStatus::Failure;
        result.message =
            "Rejected unsafe path component (user_id, video_id or extension): the "
            "operation was aborted before touching the file system.";
        return result;
    }

    const std::filesystem::path userDirectoryPath = userDirectory(userId);
    const std::filesystem::path destination = userDirectoryPath / std::string(videoId);

    std::error_code ec;
    const bool userDirectoryCreated =
        std::filesystem::create_directories(userDirectoryPath, ec);
    if (ec) {
        result.status = StorageStatus::Failure;
        result.message = "Cannot create the user directory: " + ec.message();
        return result;
    }
    EmptyDirectoryGuard userDirectoryGuard(userDirectoryPath, userDirectoryCreated);

    // Staging hermano del destino (mismo volumen) con nombre único.
    std::string stagingError;
    const std::optional<std::filesystem::path> stagingDirectory =
        StagingPublisher::createStagingDirectory(userDirectoryPath, destination,
                                                 stagingError);
    if (!stagingDirectory.has_value()) {
        result.status = StorageStatus::Failure;
        result.message = stagingError;
        return result;
    }
    // Invariantes defensivos de rutas (patrón DIPT-19): si el temporal
    // coincidiera con una ruta crítica NO se construye el guardián ni se
    // elimina ningún path, precisamente para no arriesgar rutas ajenas.
    if (stagingDirectory->empty() || *stagingDirectory == destination ||
        *stagingDirectory == userDirectoryPath || *stagingDirectory == m_storageRoot) {
        result.status = StorageStatus::Failure;
        result.message =
            "Unsafe temporary staging path was rejected: " + stagingDirectory->string();
        return result;
    }
    // Cualquier salida posterior retira únicamente el staging de esta operación.
    StagingDirectoryGuard stagingGuard(*stagingDirectory);

    const std::filesystem::path sourceFile =
        *stagingDirectory / sourceFileName(extension);
    {
        std::ofstream output(sourceFile, std::ios::binary | std::ios::trunc);
        if (!output.is_open()) {
            result.status = StorageStatus::Failure;
            result.message = "Cannot create the source file: " + sourceFile.string();
            return result;
        }
        output.write(content.data(), static_cast<std::streamsize>(content.size()));
        output.close();
        if (!output) {
            result.status = StorageStatus::Failure;
            result.message = "Cannot write the source file: " + sourceFile.string();
            return result;
        }
    }

    // Verificación: el archivo quedó completo con el tamaño exacto esperado
    // (paso 4 del flujo de la Sección 7.1).
    const std::uintmax_t writtenBytes = std::filesystem::file_size(sourceFile, ec);
    if (ec) {
        result.status = StorageStatus::Failure;
        result.message = "Cannot verify the written source file: " + ec.message();
        return result;
    }
    if (writtenBytes != content.size()) {
        result.status = StorageStatus::Failure;
        result.message =
            "The written source file is incomplete (" + std::to_string(writtenBytes) +
            " of " + std::to_string(content.size()) + " bytes): " + sourceFile.string();
        return result;
    }

    // Publicación exclusiva: un único movimiento atómico del staging íntegro.
    std::string moveError;
    switch (m_exclusiveMove(*stagingDirectory, destination, moveError)) {
        case ExclusiveMoveStatus::Moved:
            stagingGuard.release();
            userDirectoryGuard.release();
            result.status = StorageStatus::Stored;
            result.directory = destination;
            result.relativePath =
                (std::filesystem::path(std::string(userId)) / std::string(videoId) /
                 sourceFileName(extension))
                    .generic_string();
            return result;
        case ExclusiveMoveStatus::DestinationExists:
            // Colisión de video_id: 409 sin sobrescritura ni reintento; el
            // guardián retira el staging propio y el destino queda intacto.
            result.status = StorageStatus::DestinationExists;
            result.message =
                "The destination directory already exists, even if empty (existing "
                "destinations are never overwritten): " +
                destination.string();
            return result;
        case ExclusiveMoveStatus::Unavailable:
            // Mecanismo exclusivo no disponible: 500 (nunca 409) y sin ningún
            // fallback inseguro; el guardián retira el staging propio.
            result.status = StorageStatus::ExclusiveUnavailable;
            result.message =
                "Exclusive whole-directory move is not available on this system and "
                "no unsafe rename fallback is attempted: " +
                moveError;
            return result;
        case ExclusiveMoveStatus::Failed:
            result.status = StorageStatus::Failure;
            result.message =
                "Cannot publish the stored video directory: " + moveError;
            return result;
    }
    result.status = StorageStatus::Failure;
    result.message = "Unknown publication outcome: " + moveError;
    return result;
}

StoreResult VideoStorage::store(std::string_view userId, std::string_view extension,
                                std::string_view content) const {
    return store(userId, m_idGenerator(), extension, content);
}

RemoveResult VideoStorage::remove(std::string_view userId,
                                  std::string_view videoId) const {
    RemoveResult result;

    // Defensa en profundidad contra path traversal antes de tocar disco.
    if (!UploadValidator::isValidUserId(userId) ||
        !UploadValidator::isValidUserId(videoId)) {
        result.status = RemoveStatus::Failure;
        result.message =
            "Rejected unsafe path component (user_id or video_id): the removal "
            "was aborted before touching the file system.";
        return result;
    }

    const std::filesystem::path targetDirectory = videoDirectory(userId, videoId);
    std::error_code ec;
    const bool exists = std::filesystem::exists(targetDirectory, ec);
    if (ec) {
        result.status = RemoveStatus::Failure;
        result.message = "Cannot inspect the video directory: " + ec.message();
        return result;
    }
    if (!exists) {
        result.status = RemoveStatus::NotFound;
        result.message = "Video directory does not exist: " + targetDirectory.string();
        return result;
    }

    const bool isDirectory = std::filesystem::is_directory(targetDirectory, ec);
    if (ec || !isDirectory) {
        result.status = RemoveStatus::Failure;
        result.message =
            "Target video path is not a directory: " + targetDirectory.string();
        return result;
    }

    // Localiza el archivo original source.<ext> para conocer exactamente los
    // bytes reservados en users-api al momento de la carga.
    for (const auto& entry : std::filesystem::directory_iterator(targetDirectory, ec)) {
        if (ec) {
            break;
        }
        std::error_code entryError;
        if (entry.is_regular_file(entryError) && !entryError) {
            const std::string filename = entry.path().filename().string();
            if (filename.rfind("source.", 0) == 0) {
                const std::uintmax_t size = entry.file_size(entryError);
                if (!entryError) {
                    result.freedBytes = static_cast<std::uint64_t>(size);
                }
                break;
            }
        }
    }

    std::filesystem::remove_all(targetDirectory, ec);
    if (ec) {
        result.status = RemoveStatus::Failure;
        result.message = "Cannot remove the video directory: " + ec.message();
        return result;
    }

    // Limpia el directorio del usuario únicamente si quedó completamente vacío.
    std::error_code ignored;
    std::filesystem::remove(userDirectory(userId), ignored);

    result.status = RemoveStatus::Removed;
    return result;
}

} // namespace tecflix::streaming