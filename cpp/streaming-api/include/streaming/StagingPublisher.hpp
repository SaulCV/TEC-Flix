#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace tecflix::streaming {

/**
 * @brief Resultado del intento de mover un directorio de forma exclusiva.
 *
 * Clasifica el desenlace del movimiento exclusivo sin ambiguidades: solo
 * DestinationExists autoriza al llamador a responder "el destino ya existe"
 * (409); Unavailable y Failed son fallos de publicación (500). Ningún estado
 * implica que se haya sobrescrito contenido preexistente (Sección 8.2 de la
 * especificación DIPT-24).
 */
enum class ExclusiveMoveStatus {
    Moved,              ///< El directorio fue movido íntegro de forma exclusiva y atómica.
    DestinationExists,  ///< El destino ya existe: nada fue tocado.
    Unavailable,        ///< La operación exclusiva no está disponible en este sistema.
    Failed              ///< Otro fallo del sistema de archivos.
};

/**
 * @brief Guardián RAII que elimina un directorio staging al salir del ámbito.
 *
 * El llamador debe entregarle únicamente directorios staging creados por la
 * operación actual. Al salir del ámbito, intenta borrar esa ruta con
 * std::error_code para no lanzar desde el destructor; los errores de limpieza
 * se ignoran. Una caída abrupta del proceso no ejecuta esta limpieza.
 */
class StagingDirectoryGuard {
public:
    /**
     * @brief Construye el guardián apuntando al directorio a eliminar.
     * @param directory Ruta del directorio temporal creado por esta operación.
     */
    explicit StagingDirectoryGuard(std::filesystem::path directory)
        : m_directory(std::move(directory)) {
    }

    /**
     * @brief Retira el staging propio si aún pertenece a esta operación.
     *
     * Ignora errores de limpieza para no lanzar desde el destructor. Una caída
     * abrupta del proceso queda fuera de la garantía RAII.
     */
    ~StagingDirectoryGuard() {
        if (!m_directory.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(m_directory, ignored);
        }
    }

    /**
     * @brief Libera la propiedad del directorio temporal sin eliminarlo.
     *
     * Tras un movimiento exclusivo exitoso la ruta del staging ya no pertenece a
     * esta operación: fue renombrada íntegra hacia el destino final. Se invalida
     * el guardián para que su destructor no intente eliminar esa ruta, que esta
     * operación dejó de poseer en el instante en que el sistema operativo
     * completó el movimiento.
     */
    void release() noexcept {
        m_directory.clear();
    }

    /// Mantiene la propiedad exclusiva: el guardián no se copia ni se mueve.
    StagingDirectoryGuard(const StagingDirectoryGuard&) = delete;
    StagingDirectoryGuard& operator=(const StagingDirectoryGuard&) = delete;
    StagingDirectoryGuard(StagingDirectoryGuard&&) = delete;
    StagingDirectoryGuard& operator=(StagingDirectoryGuard&&) = delete;

private:
    std::filesystem::path m_directory; ///< Directorio temporal propiedad de este guardián.
};

/**
 * @brief Publicación exclusiva de directorios temporales (extraída de DIPT-19).
 *
 * Agrupa los helpers internos que FFmpegTranscoder usaba en su espacio de
 * nombres anónimo —creación del staging hermano, movimiento exclusivo y
 * atómico, y el guardián RAII de limpieza— para reutilizarlos también en
 * VideoStorage (DIPT-24) sin duplicar código. Es un refactor de comportamiento
 * idéntico: las pruebas de DIPT-19 deben seguir verdes y el contrato público de
 * FFmpegTranscoder no cambia (Sección 8.2 de DIPT-24).
 *
 * Las operaciones son locales al sistema de archivos. El movimiento exclusivo
 * nunca reemplaza un destino existente. El guardián elimina la ruta que recibe,
 * por lo que sus llamadores deben pasarle solo staging propio; su destructor
 * ignora errores de limpieza y no se ejecuta si el proceso cae abruptamente.
 */
class StagingPublisher {
public:
    StagingPublisher() = delete; ///< Clase de operaciones estáticas: no se instancia.

    /**
     * @brief Crea el directorio temporal exclusivo hermano del destino (condición 1).
     *
     * El nombre combina el nombre del destino, una marca de tiempo y un contador
     * de intentos; la creación con std::filesystem::create_directory es
     * exclusiva en Windows (CreateDirectoryW con ERROR_ALREADY_EXISTS) y en
     * POSIX (mkdir con EEXIST), por lo que un nombre ocupado simplemente
     * provoca otro intento. Se hacen como máximo ocho intentos. El directorio
     * se sitúa junto al destino final para que la publicación no atraviese
     * sistemas de archivos distintos.
     *
     * @param parentDirectory Directorio que contendrá el temporal (padre del destino).
     * @param outputDirectory Directorio final de la operación (para derivar el nombre base).
     * @param errorMessage Salida: razón del fallo cuando no se pudo crear el temporal.
     * @return Ruta del directorio temporal creado; std::nullopt si falló la creación.
     */
    static std::optional<std::filesystem::path> createStagingDirectory(
        const std::filesystem::path& parentDirectory,
        const std::filesystem::path& outputDirectory,
        std::string& errorMessage);

    /**
     * @brief Mueve el directorio staging completo al destino de forma exclusiva y atómica.
     *
     * Windows: MoveFileExW con dwFlags = 0 — sin MOVEFILE_REPLACE_EXISTING (jamás
     * reemplaza un destino existente) y sin MOVEFILE_COPY_ALLOWED (no copia entre
     * volúmenes, solo mueve dentro del mismo). std::filesystem::path almacena la
     * ruta en Windows como UTF-16 nativo (value_type = wchar_t), por lo que
     * .wstring() entrega la representación UTF-16 correcta sin pasar por la
     * codificación ANSI del sistema.
     *
     * Linux: renameat2() con RENAME_NOREPLACE (kernel ≥ 3.15), invocado vía
     * syscall() para no depender de que la glibc (≥ 2.28) lo declare. El flag
     * hace que el kernel falle con EEXIST si el destino ya existe, sin
     * reemplazarlo jamás.
     *
     * Si la operación no está disponible (sistema distinto de Windows/Linux,
     * cabeceras sin SYS_renameat2 o kernel antiguo que responde ENOSYS/EINVAL),
     * se devuelve Unavailable; NO se recurre a rename() ni a ninguna variante
     * insegura que pudiera sobrescribir un destino preexistente (Sección 8.2).
     *
     * @param source Ruta del directorio temporal (hermano del destino, mismo volumen).
     * @param destination Ruta del directorio final aún inexistente.
     * @param errorMessage Salida: detalle del fallo cuando el resultado no es Moved.
     * @return Estado exclusivo de la operación solicitada.
     */
    static ExclusiveMoveStatus moveDirectoryExclusively(
        const std::filesystem::path& source,
        const std::filesystem::path& destination,
        std::string& errorMessage);
};

} // namespace tecflix::streaming
