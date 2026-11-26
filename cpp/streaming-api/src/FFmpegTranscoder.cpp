#include "streaming/FFmpegTranscoder.hpp"
#include "streaming/StagingPublisher.hpp"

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

// El guardián RAII del directorio temporal (TempDirectoryGuard en DIPT-19) fue
// extraído como StagingDirectoryGuard en streaming/StagingPublisher.hpp para
// reutilizarlo en VideoStorage (DIPT-24) sin duplicar código. El comportamiento
// es idéntico: elimina únicamente el staging de esta operación al salir del
// ámbito y se libera con release() tras una publicación exitosa.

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

// El helper createStagingDirectory fue extraído a streaming/StagingPublisher
// (DIPT-24) para reutilizarlo en VideoStorage sin duplicar código; su
// comportamiento es idéntico (staging hermano del destino, nombre único con
// timestamp e intentos, creación exclusiva).

// ---------------------------------------------------------------------------
// Movimiento exclusivo y publicación del directorio completo
// ---------------------------------------------------------------------------

// El enum ExclusiveMoveStatus y el helper moveDirectoryExclusively fueron
// extraídos a streaming/StagingPublisher (DIPT-24) para reutilizarlos en
// VideoStorage sin duplicar código; su comportamiento es idéntico: MoveFileExW
// con dwFlags = 0 en Windows y renameat2() con RENAME_NOREPLACE en Linux, sin
// alternativa insegura cuando el mecanismo exclusivo no está disponible.

/**
 * @brief Publica el directorio temporal moviéndolo íntegro al destino final (5.4 / 6.7).
 *
 * Estrategia aprobada: un único movimiento exclusivo y atómico del directorio staging
 * completo hacia outputDirectory, implementado por StagingPublisher::moveDirectoryExclusively():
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
    switch (StagingPublisher::moveDirectoryExclusively(stagingDirectory, outputDirectory,
                                                       moveError)) {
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
        StagingPublisher::createStagingDirectory(parentDirectory, outputDirectory,
                                                 stagingError);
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
    StagingDirectoryGuard stagingGuard(*stagingDirectory);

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
