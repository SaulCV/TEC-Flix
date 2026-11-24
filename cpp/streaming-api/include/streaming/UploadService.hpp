#pragma once

#include "streaming/QuotaClient.hpp"
#include "streaming/UploadValidator.hpp"
#include "streaming/VideoStorage.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

/**
 * @brief Datos necesarios para procesar una solicitud multipart de carga.
 */
struct UploadRequest {
    std::string userId;          ///< Identificador recibido en la ruta.
    std::string contentLength;   ///< Content-Length HTTP literal, vacío si falta.
    std::string contentType;     ///< Content-Type principal de la solicitud.
    std::string body;            ///< Cuerpo multipart completo recibido por Crow.
};

/**
 * @brief Resultado de la orquestación de carga DIPT-24.
 *
 * Los campos de éxito solo se completan después de confirmar la reserva y
 * publicar el archivo íntegro. Los fallos de almacenamiento conservan su
 * clasificación de conflicto (409) o error de E/S (500), aunque la
 * compensación no se confirme; en ese caso nunca se afirma que la cuota fue
 * restaurada.
 */
struct UploadResult {
    int httpStatus{500};           ///< Código HTTP definido por la especificación.
    std::string error;             ///< Nombre JSON del error, vacío en éxito.
    std::uint64_t maxBytes{0};     ///< Límite configurado, relevante para 413.
    std::uint64_t requiredBytes{0};///< Tamaño del archivo que no cupo en la cuota.
    std::uint64_t availableBytes{0};///< Cuota disponible, si users-api la informó.
    bool hasAvailableBytes{false}; ///< Distingue un cero informado de un valor desconocido.
    bool rollbackConfirmed{false}; ///< true solo si users-api confirmó el delta negativo.
    std::string userId;             ///< Identificador del usuario.
    std::string videoId;            ///< UUID generado para una carga exitosa.
    std::uint64_t bytes{0};         ///< Tamaño real de la parte file.
    std::string filename;           ///< Nombre original de la parte file.
    std::string storagePath;        ///< Ruta relativa publicada bajo storage root.
};

/**
 * @brief Coordina validación, reserva de cuota y publicación del archivo.
 *
 * La reserva atómica de users-api precede cualquier escritura. Un resultado
 * confirmado como ausente o incierto termina sin tocar el almacenamiento. Si
 * la reserva fue confirmada y falla después la publicación, se envía una
 * compensación negativa; solo se considera restaurada cuando users-api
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
     */
    UploadService(IQuotaClient& quotaClient, VideoStorage& storage,
                  std::uint64_t maxVideoBytes,
                  RollbackFailureCallback rollbackFailureCallback = {});

    /**
     * @brief Ejecuta el flujo completo de una carga multipart.
     * @param request Cabeceras y cuerpo recibidos por el controlador HTTP.
     * @return Resultado de negocio listo para mapear a HTTP/JSON.
     */
    [[nodiscard]] UploadResult upload(const UploadRequest& request) const;

private:
    [[nodiscard]] UploadResult validationFailure(UploadError error) const;
    void reportRollbackFailure() const;

    IQuotaClient& m_quotaClient;
    VideoStorage& m_storage;
    UploadValidator m_validator;
    RollbackFailureCallback m_rollbackFailureCallback;
};

} // namespace tecflix::streaming
