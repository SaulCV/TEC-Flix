#include "streaming/FFmpegTranscoder.hpp"

#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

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

// ---------------------------------------------------------------------------
// Constantes de la operación de transcodificación
// ---------------------------------------------------------------------------

/// Nombre del manifiesto MPEG-DASH que FFmpeg escribe como salida del muxer DASH.
constexpr const char* kManifestFileName = "manifest.mpd";

/// Plantilla DASH del segmento de inicialización, sin directorio (ver buildTranscodeArguments).
constexpr const char* kInitSegmentTemplate = "init-stream$RepresentationID$.$ext$";

/// Plantilla DASH de los segmentos multimedia, sin directorio (ver buildTranscodeArguments).
constexpr const char* kMediaSegmentTemplate = "chunk-stream$RepresentationID$-$Number%05d$.$ext$";

/// Duración (segundos) de la sonda preliminar de decodificación de la entrada.
constexpr int kProbeDurationSeconds = 1;

/// Intentos máximos para crear un directorio temporal con nombre único.
constexpr int kStagingAttemptLimit = 8;

/// Tamaño máximo (bytes) leído al inspeccionar el manifiesto para validarlo.
constexpr std::size_t kManifestInspectionLimit = 64 * 1024;

/**
 * @brief Marcadores de stderr que atribuyen de forma positiva el fallo de la sonda al
 *        contenido del archivo de entrada.
 *
 * Son mensajes que emiten los demultiplexores y decodificadores de FFmpeg cuando el
 * propio archivo no puede leerse ni interpretarse (p. ej. un MP4 truncado sin átomo
 * moov, o un bitstream corrupto durante la decodificación). No se clasifica ningún
 * fallo de sonda como InvalidInputFile por el simple hecho de su código de salida:
 * estos marcadores solo se evalúan cuando la entrada ya se verificó como existente y
 * legible y el proceso sí se inició, de modo que un fallo de lanzamiento, un problema
 * de permisos o un error de entorno jamás se atribuyen indebidamente a la entrada.
 */
constexpr const char* const kInputAttributionMarkers[] = {
    "invalid data found when processing input",
    "moov atom not found",
    "could not find stream information",
    "does not contain any stream",
    "error while decoding",
};

// ---------------------------------------------------------------------------
// Utilidades de limpieza
// ---------------------------------------------------------------------------

/**
 * @brief Envoltorio RAII que elimina un directorio temporal al salir del ámbito.
 *
 * Solo se le confían directorios creados por la operación actual (el staging de la
 * transcodificación), lo que garantiza el cumplimiento de la regla 6.7 sin ramas de
 * limpieza manuales en cada salida de error. Todas las eliminaciones usan sobrecargas
 * con std::error_code para no lanzar excepciones desde el destructor.
 */
class TempDirectoryGuard {
public:
    /**
     * @brief Construye el guardián apuntando al directorio a eliminar.
     * @param directory Ruta del directorio temporal creado por esta operación.
     */
    explicit TempDirectoryGuard(std::filesystem::path directory)
        : m_directory(std::move(directory)) {
    }

    ~TempDirectoryGuard() {
        if (!m_directory.empty()) {
            std::error_code ignored;
            std::filesystem::remove_all(m_directory, ignored);
        }
    }

    /**
     * @brief Libera la propiedad del directorio temporal sin eliminarlo.
     *
     * Tras un movimiento exclusivo exitoso la ruta del staging ya no pertenece a esta
     * operación: fue renombrada íntegra hacia el destino final. Se invalida el guardián
     * para que su destructor no intente eliminar esa ruta, que esta operación dejó de
     * poseer en el instante en que el sistema operativo completó el movimiento.
     */
    void release() noexcept {
        m_directory.clear();
    }

    TempDirectoryGuard(const TempDirectoryGuard&) = delete;
    TempDirectoryGuard& operator=(const TempDirectoryGuard&) = delete;
    TempDirectoryGuard(TempDirectoryGuard&&) = delete;
    TempDirectoryGuard& operator=(TempDirectoryGuard&&) = delete;

private:
    std::filesystem::path m_directory; ///< Directorio temporal propiedad de este guardián.
};

// ---------------------------------------------------------------------------
// Construcción de resultados y resolución de FFmpeg
// ---------------------------------------------------------------------------

/**
 * @brief Construye un resultado de fallo inmutable con el código y mensaje dados.
 * @param code Categoría de error según TranscodeErrorCode.
 * @param message Descripción diagnóstica del fallo.
 * @return Instancia de TranscodeResult en estado de error.
 */
TranscodeResult makeFailure(TranscodeErrorCode code, std::string message) {
    return TranscodeResult::failure(code, std::move(message));
}

/**
 * @brief Resuelve la ruta del ejecutable FFmpeg según configuración y entorno (6.6).
 *
 * Orden de precedencia: la ruta explícita de TranscodeConfig, la variable de entorno
 * FFMPEG_PATH y, en último término, el nombre "ffmpeg" buscado en el PATH del sistema.
 * La búsqueda en PATH la realiza el runner de procesos inyectado, sin shells.
 *
 * @param config Parámetros de la operación de transcodificación.
 * @return Cadena con el ejecutable a invocar.
 */
std::string resolveFfmpegPath(const TranscodeConfig& config) {
    if (!config.getFFmpegPath().empty()) {
        return config.getFFmpegPath();
    }
    if (const char* environmentPath = std::getenv("FFMPEG_PATH");
        environmentPath != nullptr && environmentPath[0] != '\0') {
        return environmentPath;
    }
    return "ffmpeg";
}

/**
 * @brief Convierte un estado de lanzamiento en texto para mensajes de error.
 * @param status Estado devuelto por el runner de procesos.
 * @return Cadena descriptiva breve del estado.
 */
std::string describeLaunchStatus(ProcessLaunchStatus status) {
    switch (status) {
        case ProcessLaunchStatus::ExecutableNotFound:
            return "executable not found";
        case ProcessLaunchStatus::LaunchFailed:
            return "launch denied by the operating system";
        case ProcessLaunchStatus::Launched:
            return "launched";
    }
    return "unknown status";
}

// ---------------------------------------------------------------------------
// Validación de la entrada
// ---------------------------------------------------------------------------

/**
 * @brief Comprueba que la entrada exista, sea un archivo regular y sea abrible en lectura.
 *
 * Corresponde a la sección 5.1: un archivo inexistente o inaccesible cancela la
 * operación antes de invocar FFmpeg. Se usa std::ifstream sin banderas de excepción
 * para verificar la apertura sin lanzar errores.
 *
 * @param inputPath Ruta al archivo de video de entrada.
 * @return Cadena vacía si la entrada es accesible; mensaje diagnóstico en caso contrario.
 */
std::string inputAccessibilityProblem(const std::filesystem::path& inputPath) {
    std::error_code ec;
    const bool exists = std::filesystem::exists(inputPath, ec);
    if (ec || !exists) {
        return "Input file does not exist or is not accessible: " + inputPath.string() +
               (ec ? " (" + ec.message() + ")" : std::string{});
    }
    const bool regular = std::filesystem::is_regular_file(inputPath, ec);
    if (ec || !regular) {
        return "Input path is not a regular file: " + inputPath.string() +
               (ec ? " (" + ec.message() + ")" : std::string{});
    }
    const std::ifstream inputStream(inputPath, std::ios::binary);
    if (!inputStream.is_open()) {
        return "Input file exists but cannot be opened for reading: " + inputPath.string();
    }
    return {};
}

// ---------------------------------------------------------------------------
// Argumentos de FFmpeg
// ---------------------------------------------------------------------------

/**
 * @brief Construye los argumentos de la sonda preliminar de la entrada.
 *
 * Decodifica el primer segundo de la entrada descartando la salida en un muxer "null".
 * Con -xerror cualquier error de lectura o decodificación termina el proceso con código
 * distinto de cero, y -v error mantiene stderr limpio para la atribución de causas.
 *
 * @param inputPath Ruta al archivo de video de entrada.
 * @return Lista de argumentos individuales (sin shell intermedio).
 */
std::vector<std::string> buildProbeArguments(const std::filesystem::path& inputPath) {
    return {
        "-hide_banner", "-v", "error", "-nostdin", "-xerror",
        "-i", inputPath.string(),
        "-t", std::to_string(kProbeDurationSeconds),
        "-f", "null", "-"
    };
}

/**
 * @brief Construye los argumentos de la transcodificación MPEG-DASH.
 *
 * Decisiones clave de la línea de comandos:
 * - `-map 0:v:0` exige el primer flujo de video de la entrada.
 * - `-map 0:a:0?` añade el primer flujo de audio solo si existe; el carácter '?' lo
 *   declara opcional y permite transcodificar videos sin pista de audio (regla 3).
 * - `-c:v` y `-c:a` usan los códecs de TranscodeConfig (H.264/libx264 y AAC por defecto,
 *   regla 3). El segundo parámetro de audio es `-c:a`, nunca `-c:c`.
 * - `-seg_duration` toma la duración de TranscodeConfig (4 segundos por defecto).
 * - La salida apunta al manifiesto dentro del staging exclusivo de la operación; `-y`
 *   evita cualquier petición interactiva y solo afecta a archivos de ese directorio
 *   temporal propio (regla 6.7).
 * - La ruta del manifiesto se entrega en formato genérico (separador '/'): el muxer DASH
 *   de FFmpeg calcula el directorio de la salida a partir de la última ocurrencia de '/'
 *   en la URL; con los separadores nativos de Windows ('\') ese cálculo falla, el
 *   directorio queda vacío y los segmentos se escribirían en el directorio de trabajo
 *   del proceso en lugar del staging.
 * - `-init_seg_name` y `-media_seg_name` fijan explícitamente las plantillas DASH por
 *   defecto, SIN directorio: al escribir cada archivo el muxer antepone el directorio del
 *   manifiesto (por lo que los segmentos caen dentro del staging) y el manifiesto solo
 *   registra la plantilla literal, de modo que el MPD publicado referencia los .m4s con
 *   rutas relativas correctas y nunca expone rutas absolutas del staging.
 *
 * @param inputPath Ruta al archivo de video de entrada.
 * @param stagingDirectory Directorio temporal exclusivo donde se generará la salida.
 * @param config Parámetros de códecs, duración de segmento y ruta de FFmpeg.
 * @return Lista de argumentos individuales (sin shell intermedio).
 */
std::vector<std::string> buildTranscodeArguments(const std::filesystem::path& inputPath,
                                                 const std::filesystem::path& stagingDirectory,
                                                 const TranscodeConfig& config) {
    return {
        "-hide_banner", "-v", "error", "-nostdin", "-y",
        "-i", inputPath.string(),
        "-map", "0:v:0",
        "-map", "0:a:0?",
        "-c:v", config.getVideoCodec(),
        "-c:a", config.getAudioCodec(),
        "-f", "dash",
        "-seg_duration", std::to_string(config.getSegmentDuration().count()),
        "-use_template", "1",
        "-use_timeline", "1",
        "-init_seg_name", kInitSegmentTemplate,
        "-media_seg_name", kMediaSegmentTemplate,
        (stagingDirectory / kManifestFileName).generic_string()
    };
}

// ---------------------------------------------------------------------------
// Verificación del manifiesto MPEG-DASH
// ---------------------------------------------------------------------------

/**
 * @brief Comprueba de forma ligera que un archivo sea reconocible como manifiesto MPEG-DASH.
 *
 * No implementa un parser XML completo: lee como máximo kManifestInspectionLimit bytes
 * desde el inicio del archivo y confirma dos señales suficientes del encabezado DASH —
 * el elemento raíz `<MPD` y el namespace `urn:mpeg:dash:schema:mpd` que declara dicho
 * raíz. Un archivo con otro contenido (HTML, JSON, XML de otro formato o datos
 * arbitrarios) no satisface ambas señales a la vez. La inspección es de solo lectura,
 * no modifica el archivo y no lanza excepciones.
 *
 * @param manifestPath Ruta al archivo .mpd generado en el directorio temporal.
 * @return true si el contenido es reconocible como un manifiesto MPEG-DASH.
 */
bool looksLikeMpegDashManifest(const std::filesystem::path& manifestPath) {
    std::ifstream stream(manifestPath, std::ios::binary);
    if (!stream.is_open()) {
        return false;
    }
    std::string content(kManifestInspectionLimit, '\0');
    stream.read(content.data(), static_cast<std::streamsize>(content.size()));
    content.resize(static_cast<std::size_t>(stream.gcount()));
    const bool hasMpdRoot = content.find("<MPD") != std::string::npos;
    const bool hasDashNamespace =
        content.find("urn:mpeg:dash:schema:mpd") != std::string::npos;
    return hasMpdRoot && hasDashNamespace;
}

// ---------------------------------------------------------------------------
// Atribución de fallos de la sonda
// ---------------------------------------------------------------------------

/**
 * @brief Indica si el stderr de la sonda atribuye su fallo al propio archivo de entrada.
 *
 * No es un clasificador automático de InvalidInputFile: solo confirma la presencia de
 * mensajes positivos de los demultiplexores/decodificadores sobre el contenido leído.
 * Si no hay tal evidencia, el fallo de la sonda se reporta con otro código (por ejemplo
 * ProcessExecutionFailed) y se conserva el stderr completo para diagnóstico, sin
 * concluir nada que no haya sido verificado.
 *
 * @param standardError Stderr capturado del proceso de sonda.
 * @return true si el fallo está positivamente atribuido al contenido de la entrada.
 */
bool probeOutputSuggestsInvalidInput(const std::string& standardError) {
    std::string lowered;
    lowered.reserve(standardError.size());
    for (const unsigned char character : standardError) {
        lowered.push_back(static_cast<char>(std::tolower(character)));
    }
    for (const char* const marker : kInputAttributionMarkers) {
        if (lowered.find(marker) != std::string::npos) {
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Directorio temporal exclusivo
// ---------------------------------------------------------------------------

/**
 * @brief Crea el directorio temporal exclusivo hermano del destino (condición 1).
 *
 * El nombre combina el nombre del destino, una marca de tiempo y un contador de
 * intentos; la creación con std::filesystem::create_directory es exclusiva en
 * Windows (CreateDirectoryW con ERROR_ALREADY_EXISTS) y en POSIX (mkdir con EEXIST),
 * por lo que un nombre ocupado simplemente provoca otro intento. El directorio se
 * sitúa junto al destino final para que la posterior publicación no atraviese
 * sistemas de archivos distintos.
 *
 * @param parentDirectory Directorio que contendrá el temporal (padre del destino).
 * @param outputDirectory Directorio final de la operación (para derivar el nombre base).
 * @param errorMessage Salida: razón del fallo cuando no se pudo crear el temporal.
 * @return Ruta del directorio temporal creado; std::nullopt si falló la creación.
 */
std::optional<std::filesystem::path> createStagingDirectory(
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

// ---------------------------------------------------------------------------
// Movimiento exclusivo y publicación del directorio completo
// ---------------------------------------------------------------------------

/**
 * @brief Resultado del intento de mover un directorio de forma exclusiva.
 */
enum class ExclusiveMoveStatus {
    Moved,             ///< El directorio fue movido íntegro de forma exclusiva y atómica.
    DestinationExists, ///< El destino ya existe: nada fue tocado.
    Unavailable,       ///< La operación exclusiva no está disponible en este sistema.
    Failed             ///< Otro fallo del sistema de archivos.
};

/**
 * @brief Mueve el directorio staging completo al destino de forma exclusiva y atómica.
 *
 * Windows: MoveFileExW con dwFlags = 0 — sin MOVEFILE_REPLACE_EXISTING (jamás
 * reemplaza un destino existente) y sin MOVEFILE_COPY_ALLOWED (no copia entre
 * volúmenes, solo mueve dentro del mismo). std::filesystem::path almacena la ruta en
 * Windows como UTF-16 nativo (value_type = wchar_t), por lo que .wstring() entrega la
 * representación UTF-16 correcta sin pasar por la codificación ANSI del sistema.
 *
 * Linux: renameat2() con RENAME_NOREPLACE (kernel ≥ 3.15), invocado vía syscall()
 * para no depender de que la glibc (≥ 2.28) lo declare. El flag hace que el kernel
 * falle con EEXIST si el destino ya existe, sin reemplazarlo jamás.
 *
 * Si la operación no está disponible (sistema distinto de Windows/Linux, cabeceras
 * sin SYS_renameat2 o kernel antiguo que responde ENOSYS/EINVAL), se devuelve
 * Unavailable y el llamador lo convierte en StorageError: NO se recurre a rename() ni
 * a ninguna variante insegura que pudiera sobrescribir un destino preexistente (5.4).
 *
 * @param source Ruta del directorio temporal (hermano del destino, mismo volumen).
 * @param destination Ruta del directorio final aún inexistente.
 * @param errorMessage Salida: detalle del fallo cuando el resultado no es Moved.
 * @return Estado exclusivo de la operación solicitada.
 */
ExclusiveMoveStatus moveDirectoryExclusively(const std::filesystem::path& source,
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

/**
 * @brief Publica el directorio temporal moviéndolo íntegro al destino final (5.4 / 6.7).
 *
 * Estrategia aprobada: un único movimiento exclusivo y atómico del directorio staging
 * completo hacia outputDirectory, implementado por moveDirectoryExclusively():
 *
 * - Windows: MoveFileExW con dwFlags = 0 (sin MOVEFILE_REPLACE_EXISTING ni
 *   MOVEFILE_COPY_ALLOWED) y rutas UTF-16 nativas.
 * - Linux: renameat2() invocada con RENAME_NOREPLACE.
 *
 * Propiedades de la publicación:
 * - Jamás reemplaza ni elimina un directorio preexistente: si el destino ya existe
 *   (aunque esté vacío), el movimiento falla de forma atómica en el propio kernel y se
 *   devuelve StorageError sin tocar esa ruta (regla 5.4). No hay reclamo previo con
 *   create_directory, ni enlaces duros, ni rollback: la exclusividad la garantiza el
 *   primitivo del sistema operativo, por lo que el estado intermedio "carpeta ajena
 *   creada durante nuestra publicación" no puede existir.
 * - El staging es hermano del destino (mismo volumen), por lo que el movimiento no
 *   atraviesa sistemas de archivos distintos; si aun así ocurriera, MoveFileExW sin
 *   MOVEFILE_COPY_ALLOWED lo rechaza y se reporta StorageError en lugar de copiar.
 * - En éxito, el manifiesto y los segmentos aparecen juntos de forma atómica en el
 *   destino y el llamador libera el guardián RAII: la ruta del staging ya no pertenece
 *   a esta operación porque fue renombrada íntegra hacia el destino final.
 * - En fallo, el destino queda intacto y el guardián RAII retira los temporales de esta
 *   operación, que sigue siendo su propietario (limpieza exclusivamente propia).
 *
 * Si la operación exclusiva no está disponible en la plataforma o el kernel, se
 * devuelve StorageError sin intentar ninguna alternativa insegura. Ninguna ruta
 * preexistente ajena a la operación se crea, elimina ni sobrescribe (reglas 5.4/6.7).
 *
 * @param stagingDirectory Directorio temporal hermano ya validado con el manifiesto.
 * @param outputDirectory Directorio final; nunca se reemplaza si ya existe.
 * @return TranscodeResult de éxito con la ruta del manifiesto, o StorageError.
 */
TranscodeResult publishStaging(const std::filesystem::path& stagingDirectory,
                               const std::filesystem::path& outputDirectory) {
    std::string moveError;
    switch (moveDirectoryExclusively(stagingDirectory, outputDirectory, moveError)) {
        case ExclusiveMoveStatus::Moved:
            return TranscodeResult::success(outputDirectory / kManifestFileName);
        case ExclusiveMoveStatus::DestinationExists:
            return makeFailure(
                TranscodeErrorCode::StorageError,
                "The output directory already exists, even if empty (existing "
                "destinations are never overwritten): " +
                    outputDirectory.string());
        case ExclusiveMoveStatus::Unavailable:
            return makeFailure(
                TranscodeErrorCode::StorageError,
                "Exclusive whole-directory move is not available on this system and no "
                "unsafe rename fallback is attempted: " +
                    moveError);
        case ExclusiveMoveStatus::Failed:
            return makeFailure(TranscodeErrorCode::StorageError,
                               "Cannot publish the transcoded output directory: " +
                                   moveError);
    }
    return makeFailure(TranscodeErrorCode::StorageError,
                       "Unknown publication outcome: " + moveError);
}

} // namespace

FFmpegTranscoder::FFmpegTranscoder(IProcessRunner& processRunner)
    : m_processRunner(processRunner) {
}

TranscodeResult FFmpegTranscoder::transcode(const std::filesystem::path& inputPath,
                                            const std::filesystem::path& outputDirectory,
                                            const TranscodeConfig& config) {
    // 0. Validación de la configuración: una duración de segmento no positiva
    // produciría una salida DASH inválida, por lo que se rechaza antes de invocar
    // FFmpeg o tocar el sistema de archivos. TranscodeErrorCode no incluye un código
    // de configuración (contrato congelado), así que se usa ProcessExecutionFailed
    // con un mensaje que deja claro que FFmpeg no fue ejecutado.
    if (config.getSegmentDuration().count() <= 0) {
        return makeFailure(
            TranscodeErrorCode::ProcessExecutionFailed,
            "Invalid configuration: the segment duration must be greater than zero "
            "seconds (FFmpeg was not invoked).");
    }

    // 1. Validación previa de la entrada (reglas 1 y 5.1): existencia, tipo y lectura.
    if (inputPath.empty()) {
        return makeFailure(TranscodeErrorCode::InputNotFound, "The input path is empty.");
    }
    const std::string inputProblem = inputAccessibilityProblem(inputPath);
    if (!inputProblem.empty()) {
        return makeFailure(TranscodeErrorCode::InputNotFound, inputProblem);
    }

    // 2. Política de no sobrescritura: fallo temprano si el destino ya existe, aunque
    // esté vacío. El movimiento exclusivo de publishStaging vuelve a detectarlo de forma
    // atómica en el kernel en el instante de publicar (sin ventanas de carrera).
    if (outputDirectory.empty()) {
        return makeFailure(TranscodeErrorCode::StorageError,
                           "The output directory path is empty.");
    }
    std::error_code ec;
    const bool outputExists = std::filesystem::exists(outputDirectory, ec);
    if (ec) {
        return makeFailure(TranscodeErrorCode::StorageError,
                           "Cannot inspect the output directory: " + ec.message());
    }
    if (outputExists) {
        return makeFailure(
            TranscodeErrorCode::StorageError,
            "The output directory already exists, even if empty (existing destinations "
            "are never overwritten): " +
                outputDirectory.string());
    }

    // 3. Resolución de FFmpeg y sonda preliminar de la entrada (6.6, 5.2 y 5.3). La
    // sonda corre antes de crear directorios para no dejar artefactos si FFmpeg falta.
    const std::string ffmpegPath = resolveFfmpegPath(config);

    const ProcessResult probe = m_processRunner.run(ffmpegPath, buildProbeArguments(inputPath));
    if (probe.launchStatus != ProcessLaunchStatus::Launched) {
        // 5.3: FFmpeg no instalado o no ejecutable; jamás se atribuye a la entrada.
        return makeFailure(
            TranscodeErrorCode::FFmpegNotFound,
            "FFmpeg could not be started for the input validation probe (" +
                describeLaunchStatus(probe.launchStatus) + "): " + probe.standardError);
    }
    if (probe.exitCode != 0) {
        if (probeOutputSuggestsInvalidInput(probe.standardError)) {
            // Error de entrada comprobado: la sonda verificó que el archivo existe y es
            // legible, el proceso se inició y los demultiplexores reportaron que su
            // contenido no puede procesarse (5.2).
            return makeFailure(
                TranscodeErrorCode::InvalidInputFile,
                "FFmpeg cannot process the input file (validation probe exit code " +
                    std::to_string(probe.exitCode) + "): " + probe.standardError);
        }
        // La sonda falló, pero no hay evidencia que permita culpar al archivo: la causa
        // podría ser de entorno o de ejecución. No se concluye indebidamente (5.5).
        return makeFailure(
            TranscodeErrorCode::ProcessExecutionFailed,
            "The FFmpeg input validation probe failed (exit code " +
                std::to_string(probe.exitCode) +
                "); the input existed and was readable, but the cause could not be "
                "attributed to it. stderr: " +
                probe.standardError);
    }

    // 4. Directorio temporal exclusivo hermano del destino (condición 1). Únicamente se
    // crean directorios padre faltantes; nunca se elimina una carpeta preexistente.
    const std::filesystem::path parentDirectory = outputDirectory.parent_path();
    if (!parentDirectory.empty()) {
        std::filesystem::create_directories(parentDirectory, ec);
        if (ec) {
            return makeFailure(
                TranscodeErrorCode::StorageError,
                "Cannot create the missing parent directories of the output: " +
                    ec.message());
        }
    }

    std::string stagingError;
    const std::optional<std::filesystem::path> stagingDirectory =
        createStagingDirectory(parentDirectory, outputDirectory, stagingError);
    if (!stagingDirectory.has_value()) {
        return makeFailure(TranscodeErrorCode::StorageError, stagingError);
    }
    // Invariantes defensivos de rutas: el temporal jamás debe coincidir con el destino,
    // la entrada ni su propio padre. Si se violaran, NO se construye el guardián de
    // limpieza ni se elimina ningún path, precisamente para no arriesgar la destrucción
    // de rutas que esta operación no llegó a crear ni posee.
    if (stagingDirectory->empty() || *stagingDirectory == outputDirectory ||
        *stagingDirectory == inputPath || *stagingDirectory == parentDirectory) {
        return makeFailure(TranscodeErrorCode::StorageError,
                           "Unsafe temporary staging path was rejected: " +
                               stagingDirectory->string());
    }
    // Cualquier salida posterior retira los temporales de esta operación (regla 6.7).
    TempDirectoryGuard stagingGuard(*stagingDirectory);

    // 5. Transcodificación MPEG-DASH (reglas 2, 3, 4 y 6; códecs desde TranscodeConfig).
    const ProcessResult conversion =
        m_processRunner.run(ffmpegPath,
                            buildTranscodeArguments(inputPath, *stagingDirectory, config));
    if (conversion.launchStatus != ProcessLaunchStatus::Launched) {
        // 5.3 también cubre el caso de un FFmpeg que no puede ejecutarse.
        return makeFailure(
            TranscodeErrorCode::FFmpegNotFound,
            "FFmpeg could not be started for the transcodification (" +
                describeLaunchStatus(conversion.launchStatus) + "): " +
                conversion.standardError);
    }
    if (conversion.exitCode != 0) {
        // 5.5: FFmpeg finalizó con código de error → la transcodificación falló.
        return makeFailure(
            TranscodeErrorCode::ProcessExecutionFailed,
            "FFmpeg transcodification failed (exit code " +
                std::to_string(conversion.exitCode) + "): " + conversion.standardError);
    }

    // 6. Verificación del manifiesto dentro del staging (regla 7 / 4.7). No basta con
    // que el proceso haya creado "algún archivo": debe existir el .mpd y ser
    // reconocible como manifiesto MPEG-DASH (inspección ligera, sin parser XML).
    const std::filesystem::path stagedManifest = *stagingDirectory / kManifestFileName;
    if (!std::filesystem::is_regular_file(stagedManifest, ec) || ec) {
        return makeFailure(
            TranscodeErrorCode::OutputManifestMissing,
            "The expected MPEG-DASH manifest was not generated: " +
                stagedManifest.string() + (ec ? " (" + ec.message() + ")" : std::string{}));
    }
    if (!looksLikeMpegDashManifest(stagedManifest)) {
        return makeFailure(
            TranscodeErrorCode::OutputManifestMissing,
            "The generated manifest is not recognizable as an MPEG-DASH MPD document: " +
                stagedManifest.string());
    }

    // 7. Publicación: un único movimiento exclusivo del directorio staging íntegro
    // hacia el destino final (MoveFileExW con dwFlags = 0 en Windows; renameat2 con
    // RENAME_NOREPLACE en Linux). Nunca se reemplaza ni se elimina un destino
    // preexistente, y la aparición del directorio completo es atómica para cualquier
    // consumidor: manifiesto y segmentos juntos.
    TranscodeResult result = publishStaging(*stagingDirectory, outputDirectory);
    if (result.isSuccess()) {
        // El staging ya no existe como ruta propia: fue renombrado íntegro hacia el
        // destino. Se libera el guardián para que su destructor no intente limpiar una
        // ruta que esta operación dejó de poseer al publicar (limpieza solo mientras el
        // temporal siga siendo de esta operación).
        stagingGuard.release();
    }
    return result;
}

} // namespace tecflix::streaming
