#pragma once

#include <cstdint>
#include <optional>
#include <string>

namespace tecflix::streaming {

/**
 * @brief Clasificación del resultado de una reserva de cuota (Sección 7.2).
 *
 * Distingue las dos clases de fallo de la especificación DIPT-24, que tienen
 * garantías diferentes:
 *
 * - Clase A (ConnectionFailed): la solicitud nunca llegó a enviarse por
 *   completo (rechazo de conexión, fallo de DNS o de conexión). Se garantiza
 *   que users-api no aplicó el delta, es decir, que NO hay reserva.
 * - Clase B (Uncertain): la solicitud se envió y la respuesta no llegó a
 *   confirmarse (timeout, corte tras enviar, respuesta truncada o JSON
 *   ilegible). NO se puede saber si users-api aplicó el delta: la reserva
 *   queda como incierta y jamás se afirma reversión en ninguna dirección.
 */
enum class QuotaReservationStatus {
    Applied,           ///< 200 completo y legible: reserva aplicada y confirmada.
    InsufficientQuota, ///< 403 completo: confirmado como NO aplicada.
    UserNotFound,      ///< 404 completo: confirmado como NO aplicada.
    ConnectionFailed,  ///< Clase A: nunca se envió por completo → sin reserva.
    Uncertain,         ///< Clase B: resultado incierto → reserva por confirmar.
};

/**
 * @brief Resultado de una reserva (o compensación) de cuota.
 *
 * Un delta positivo reserva espacio (paso 2 del flujo de §7.1); un delta
 * negativo compensa (§7.5). El campo availableBytes solo se llena si la
 * respuesta de users-api lo incluyó; su PATCH actual no lo envía en un 403.
 */
struct QuotaReservation {
    QuotaReservationStatus status{QuotaReservationStatus::Uncertain}; ///< Clasificación.
    std::string message; ///< Detalle diagnóstico (no se promete reversión).
    std::optional<std::uint64_t> availableBytes; ///< Bytes disponibles si la respuesta los incluyó.

    /**
     * @brief Indica si users-api confirmó que aplicó el delta.
     * @return true únicamente para una respuesta completa HTTP 200.
     */
    [[nodiscard]] bool reservationApplied() const noexcept {
        return status == QuotaReservationStatus::Applied;
    }

    /**
     * @brief Indica si está confirmada la ausencia de reserva.
     * @return true para 403, 404 o fallo confirmado antes de enviar la solicitud.
     */
    [[nodiscard]] bool reservationConfirmedAbsent() const noexcept {
        return status == QuotaReservationStatus::InsufficientQuota ||
               status == QuotaReservationStatus::UserNotFound ||
               status == QuotaReservationStatus::ConnectionFailed;
    }

    /**
     * @brief Indica si el resultado de la operación quedó incierto (clase B).
     * @return true cuando no puede confirmarse si users-api aplicó el delta.
     */
    [[nodiscard]] bool reservationUncertain() const noexcept {
        return status == QuotaReservationStatus::Uncertain;
    }
};

/**
 * @brief Interfaz pura del cliente de cuota contra users-api (patrón I*).
 *
 * Permite sustituir la implementación por un doble falso en las pruebas, al
 * estilo de ITranscoder/IProcessRunner: la orquestación (UploadService, B4)
 * depende solo de esta interfaz y no conoce HTTP ni Asio.
 */
class IQuotaClient {
public:
    virtual ~IQuotaClient() = default;

    /**
     * @brief Reserva (o compensa) cuota de almacenamiento para un usuario.
     *
     * Emite PATCH /users/<user_id>/quota con {"delta_bytes": N}. Un delta
     * positivo incrementa used_bytes; uno negativo lo decrementa (rollback de
     * §7.5). La llamada es síncrona y está acotada por el deadline configurado.
     *
     * @param userId Identificador del usuario (validado por la capa de ruta).
     * @param deltaBytes Bytes a reservar (positivo) o liberar (negativo).
     * @return Resultado clasificado con las garantías documentadas en §7.2.
     */
    virtual QuotaReservation reserve(const std::string& userId,
                                     std::int64_t deltaBytes) = 0;
};

} // namespace tecflix::streaming
