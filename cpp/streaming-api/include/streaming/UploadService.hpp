#pragma once

#include "streaming/FFmpegTranscoder.hpp"
#include "streaming/QuotaClient.hpp"
#include "streaming/UploadValidator.hpp"
#include "streaming/VideoStorage.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

/**
 * @brief Datos de entrada que el controlador entrega al servicio de carga.
 *
 * Crow entrega el cuerpo ya acumulado completo. Por ello, la comprobación de
 * Content-Length no limita el buffering previo al handler; véase el README.
 */
struct UploadRequest {
    std::string userId;          ///< Identificador recibido en la ruta.
    std::string contentLength;   ///< Content-Length HTTP literal, vacío si falta.
    std::string contentType;     ///< Content-Type principal de la solicitud.
    std::string body;            ///< Cuerpo multipart completo recibido por Crow.
};

/**
 * @brief Resultado de negocio que el controlador convierte a HTTP y JSON.
 *
 * Los campos de éxito solo se completan después de confirmar la reserva y
 * publicar el archivo íntegro. Los fallos de almacenamiento conservan su
 * clasificación de conflicto (409) o error de E/S (500), aunque la
 * compensación no se confirme; en ese caso nunca se afirma que la cuota fue
 * restaurada.
 */
struct UploadResult {
    int httpStatus{500};            ///< Código HTTP final (201 en éxito).
    std::string error;              ///< Nombre JSON del error; vacío en éxito.
    std::uint64_t maxBytes{0};      ///< Límite configurado, incluido en el 413.
    std::uint64_t requiredBytes{0}; ///< Tamaño del archivo rechazado por cuota (403).
    std::uint64_t availableBytes{0};///< Cuota disponible, si users-api la informó.
    bool hasAvailableBytes{false};  ///< Distingue un cero informado de un valor desconocido.
    bool rollbackConfirmed{false};  ///< true solo si users-api confirmó el delta negativo.
    std::string userId;             ///< Identificador del usuario.
    std::string videoId;            ///< UUID generado para una carga exitosa.
    std::uint64_t bytes{0};         ///< Tamaño real de la parte file.
    std::string filename;           ///< Nombre original de la parte file.
    std::string storagePath;        ///< Ruta relativa publicada bajo storage root.
};

/**
 * @brief Coordina validación, reserva de cuota, publicación y transcodificación DASH.
 *
 * La reserva atómica de users-api precede cualquier escritura. Un resultado
 * confirmado como ausente o incierto termina sin tocar el almacenamiento. Si
 * la reserva fue confirmada y falla después la publicación o la transcodificación,
 * se envía una compensación negativa; solo se considera restaurada cuando users-api
 * confirma esa compensación con HTTP 200. No existe una transacción distribuida
 * entre el servicio y el sistema de archivos (DIPT-24 §7.2–§7.5).
 *
 * La instancia no conserva estado mutable por solicitud y puede usarse desde
 * los hilos concurrentes de Crow.
 */
class UploadService final {
public:
    /// Callback invocado cuando no se puede confirmar una compensación de cuota.
    using RollbackFailureCallback = std::function<void()>;

    /**
     * @brief Construye el servicio con sus dependencias sustituibles.
     * @param quotaClient Cliente de cuota compartido por referencia.
     * @param storage Almacén de videos compartido por referencia.
     * @param maxVideoBytes Límite máximo de bytes de archivo.
     * @param rollbackFailureCallback Callback para incrementar la métrica de fallos.
     * @param transcoder Transcodificador MPEG-DASH opcional; si es nullptr se omite.
     */
    UploadService(IQuotaClient& quotaClient, VideoStorage& storage,
                  std::uint64_t maxVideoBytes,
                  RollbackFailureCallback rollbackFailureCallback = {},
                  FFmpegTranscoder* transcoder = nullptr);

    /**
     * @brief Valida, reserva la cuota, publica el archivo recibido y genera DASH.
     *
     * Las validaciones preceden la llamada a users-api. Una reserva incierta
     * termina sin escribir; solo una reserva confirmada puede avanzar al
     * almacenamiento. Si este falla, se intenta compensar y el resultado
     * conserva el error original aunque la compensación no se confirme.
     *
     * @param request Ruta, cabeceras y cuerpo multipart recibidos por Crow.
     * @return Estado HTTP, datos de éxito o error y confirmación de rollback.
     */
    [[nodiscard]] UploadResult upload(const UploadRequest& request) const;

private:
    /**
     * @brief Traduce un error de validación al resultado HTTP definido.
     * @param error Categoría de validación que se produjo.
     * @return Resultado con estado HTTP y nombre JSON del error.
     */
    [[nodiscard]] UploadResult validationFailure(UploadError error) const;

    /**
     * @brief Registra y contabiliza una compensación que no se confirmó.
     * No permite concluir si la cuota sigue reservada o fue liberada.
     */
    void reportRollbackFailure() const;

    IQuotaClient& m_quotaClient;
    VideoStorage& m_storage;
    UploadValidator m_validator;
    RollbackFailureCallback m_rollbackFailureCallback;
    FFmpegTranscoder* m_transcoder{nullptr};
};

} // namespace tecflix::streaming