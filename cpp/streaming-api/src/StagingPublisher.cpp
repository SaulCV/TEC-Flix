#include "streaming/StagingPublisher.hpp"

#include <chrono>
#include <system_error>
#include <utility>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#if defined(__linux__)
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

// RENAME_NOREPLACE vive en <linux/fs.h> (no incluido por portabilidad) y AT_FDCWD
// puede quedar tras niveles de feature macros; se definen los valores oficiales de
// Linux cuando el entorno no los expone. Ambos se usan para el movimiento exclusivo
// del directorio completo en la rama POSIX.
#ifndef RENAME_NOREPLACE
#define RENAME_NOREPLACE (1 << 0)
#endif
#ifndef AT_FDCWD
#define AT_FDCWD (-100)
#endif
#endif
#endif

namespace tecflix::streaming {

namespace {

/// Intentos máximos para crear un directorio temporal con nombre único.
constexpr int kStagingAttemptLimit = 8;

} // namespace

std::optional<std::filesystem::path> StagingPublisher::createStagingDirectory(
    const std::filesystem::path& parentDirectory,
    const std::filesystem::path& outputDirectory,
    std::string& errorMessage) {
    const auto timestamp = std::chrono::duration_cast<std::chrono::nanoseconds>(
                               std::chrono::system_clock::now().time_since_epoch())
                               .count();
    std::string baseName = outputDirectory.filename().string();
    if (baseName.empty()) {
        baseName = "output";
    }
    for (int attempt = 0; attempt < kStagingAttemptLimit; ++attempt) {
        const std::filesystem::path candidate =
            parentDirectory / ("." + baseName + ".staging-" + std::to_string(timestamp) +
                               "-" + std::to_string(attempt));
        std::error_code ec;
        if (std::filesystem::create_directory(candidate, ec)) {
            return candidate;
        }
        if (ec) {
            errorMessage =
                "Cannot create the temporary staging directory: " + ec.message();
            return std::nullopt;
        }
        // false sin error: el nombre ya existe; se reintenta con otro sufijo.
    }
    errorMessage = "Could not obtain a unique temporary staging directory after " +
                   std::to_string(kStagingAttemptLimit) + " attempts.";
    return std::nullopt;
}

ExclusiveMoveStatus StagingPublisher::moveDirectoryExclusively(
    const std::filesystem::path& source,
    const std::filesystem::path& destination,
    std::string& errorMessage) {
#ifdef _WIN32
    // En Windows path::wstring() es la representación nativa UTF-16; no hay
    // conversión por codificación ancha intermedia que pueda perder caracteres.
    const std::wstring sourceNative = source.wstring();
    const std::wstring destinationNative = destination.wstring();
    // dwFlags = 0: sin MOVEFILE_REPLACE_EXISTING (nunca sustituye un destino
    // preexistente) y sin MOVEFILE_COPY_ALLOWED (nunca copia entre volúmenes).
    if (MoveFileExW(sourceNative.c_str(), destinationNative.c_str(), 0) != FALSE) {
        return ExclusiveMoveStatus::Moved;
    }
    const DWORD lastError = GetLastError();
    switch (lastError) {
        case ERROR_ALREADY_EXISTS:
        case ERROR_FILE_EXISTS:
        case ERROR_DIR_NOT_EMPTY:
            return ExclusiveMoveStatus::DestinationExists;
        case ERROR_NOT_SAME_DEVICE:
            errorMessage =
                "The staging directory and the output directory are not on the same "
                "volume (MoveFileExW without MOVEFILE_COPY_ALLOWED refuses to copy): " +
                std::system_category().message(static_cast<int>(lastError));
            return ExclusiveMoveStatus::Failed;
        default:
            errorMessage =
                "MoveFileExW could not move the staging directory into place: " +
                std::system_category().message(static_cast<int>(lastError));
            return ExclusiveMoveStatus::Failed;
    }
#elif defined(__linux__)
    // syscall() evita depender de que la glibc declare renameat2() (requiere ≥ 2.28);
    // RENAME_NOREPLACE garantiza que el kernel falle con EEXIST sin reemplazar jamás
    // un directorio de destino preexistente, aun si otro proceso lo crea en paralelo.
    if (::syscall(SYS_renameat2, AT_FDCWD, source.c_str(), AT_FDCWD,
                  destination.c_str(), RENAME_NOREPLACE) == 0) {
        return ExclusiveMoveStatus::Moved;
    }
    const int errorNumber = errno;
    if (errorNumber == EEXIST || errorNumber == ENOTEMPTY) {
        return ExclusiveMoveStatus::DestinationExists;
    }
    if (errorNumber == ENOSYS || errorNumber == EINVAL) {
        // Kernel sin renameat2 o sin RENAME_NOREPLACE: no existe una alternativa
        // exclusiva y segura, por lo que NO se recurre a rename() a ciegas.
        errorMessage =
            "renameat2(RENAME_NOREPLACE) is not supported by this kernel: " +
            std::system_category().message(errorNumber);
        return ExclusiveMoveStatus::Unavailable;
    }
    errorMessage = "renameat2(RENAME_NOREPLACE) failed: " +
                   std::system_category().message(errorNumber);
    return ExclusiveMoveStatus::Failed;
#else
    static_cast<void>(source);
    static_cast<void>(destination);
    errorMessage =
        "exclusive whole-directory move (MoveFileExW / renameat2) is not implemented "
        "on this platform";
    return ExclusiveMoveStatus::Unavailable;
#endif
}

} // namespace tecflix::streaming
