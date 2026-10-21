#pragma once

#include <filesystem>
#include <string>
#include <utility>

namespace tecflix::streaming {

/**
 * @brief Categorización de errores posibles durante la transcodificación a MPEG-DASH.
 */
enum class TranscodeErrorCode {
    None = 0,               ///< Operación completada con éxito.
    InputNotFound,          ///< El archivo de entrada no existe o no es accesible (Sección 5.1).
    InvalidInputFile,       ///< El archivo de entrada no es procesable o está dañado (Sección 5.2).
    FFmpegNotFound,         ///< El binario de FFmpeg no está disponible en el sistema (Sección 5.3).
    StorageError,           ///< Fallo al crear directorios o escribir archivos en destino (Sección 5.4).
    ProcessExecutionFailed, ///< El proceso FFmpeg finalizó con un código de retorno de error (Sección 5.5).
    OutputManifestMissing   ///< El proceso finalizó pero no se generó el manifiesto .mpd esperado (Regla 4.7).
};

/**
 * @brief Representa de forma inmutable el resultado de una operación de transcodificación.
 *
 * Comunica el estado de finalización, códigos de error y rutas resultantes sin requerir
 * el lanzamiento de excepciones para flujos de error controlados.
 */
class TranscodeResult {
public:
    /**
     * @brief Construye un resultado exitoso que referencia el manifiesto generado.
     * @param manifestPath Ruta al archivo .mpd creado en el directorio de destino.
     * @return Instancia inmutable con estado exitoso y código TranscodeErrorCode::None.
     */
    [[nodiscard]] static TranscodeResult success(std::filesystem::path manifestPath) {
        return TranscodeResult(true, TranscodeErrorCode::None, "", std::move(manifestPath));
    }

    /**
     * @brief Construye un resultado de error con su código y mensaje explicativo.
     * @param code Causa del fallo clasificada según TranscodeErrorCode.
     * @param message Descripción diagnóstica del error o salida del proceso.
     * @return Instancia inmutable con estado de fallo y ruta de manifiesto vacía.
     */
    [[nodiscard]] static TranscodeResult failure(TranscodeErrorCode code, std::string message) {
        return TranscodeResult(false, code, std::move(message), {});
    }

    /**
     * @brief Indica si la transcodificación concluyó satisfactoriamente.
     * @return true si la operación tuvo éxito; false en caso de fallo.
     */
    [[nodiscard]] bool isSuccess() const noexcept {
        return m_success;
    }

    /**
     * @brief Conversión booleana explícita equivalente a isSuccess().
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return isSuccess();
    }

    /**
     * @brief Obtiene el código de error asociado a la operación.
     * @return Código TranscodeErrorCode (None si la operación fue exitosa).
     */
    [[nodiscard]] TranscodeErrorCode getErrorCode() const noexcept {
        return m_errorCode;
    }

    /**
     * @brief Obtiene el mensaje descriptivo del fallo.
     * @return Cadena con el mensaje de error o vacía en caso de éxito.
     */
    [[nodiscard]] const std::string& getErrorMessage() const noexcept {
        return m_errorMessage;
    }

    /**
     * @brief Obtiene la ruta al manifiesto MPEG-DASH generado.
     * @return Ruta al archivo .mpd si la operación fue exitosa, o ruta vacía en caso de fallo.
     */
    [[nodiscard]] const std::filesystem::path& getManifestPath() const noexcept {
        return m_manifestPath;
    }

private:
    TranscodeResult(
        bool success,
        TranscodeErrorCode code,
        std::string message,
        std::filesystem::path manifestPath
    )
        : m_success(success)
        , m_errorCode(code)
        , m_errorMessage(std::move(message))
        , m_manifestPath(std::move(manifestPath))
    {
    }

    bool m_success{false};
    TranscodeErrorCode m_errorCode{TranscodeErrorCode::None};
    std::string m_errorMessage;
    std::filesystem::path m_manifestPath;
};

} // namespace tecflix::streaming
