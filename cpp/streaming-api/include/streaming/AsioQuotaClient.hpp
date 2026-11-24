#pragma once

#include "streaming/QuotaClient.hpp"

#include <chrono>
#include <cstdint>
#include <string>

namespace tecflix::streaming {

/**
 * @brief Cliente de cuota HTTP síncrono sobre Asio (Sección 7.2 de DIPT-24).
 *
 * Emite PATCH /users/<user_id>/quota con cuerpo {"delta_bytes": N} contra
 * users-api (puerto 18080 por defecto, verificado en users-api) usando
 * std::chrono + Asio con un único deadline por operación. No usa librerías de
 * cliente HTTP: la solicitud y la respuesta se manejan a bajo nivel para poder
 * clasificar con precisión los estados Clase A / Clase B de §7.2:
 *
 * - Clase A (ConnectionFailed): fallo de resolución, rechazo o fallo de
 *   conexión, o corte del socket antes de haber enviado la solicitud por
 *   completo. users-api jamás la procesó → sin reserva.
 * - Clase B (Uncertain): la solicitud se envió íntegra y la respuesta no
 *   llegó a confirmarse (timeout, corte posterior, cabecera o cuerpo
 *   ilegible). El estado de la cuota es incierto → §7.2 y §7.5: jamás se
 *   afirma reversión en ninguna dirección.
 * - Confirmados (Applied / InsufficientQuota / UserNotFound): solo se aceptan
 *   respuestas completas con estado 200, 403 o 404 respectivamente; el 200
 *   además requiere un cuerpo que sea un objeto JSON legible. Los cuerpos de
 *   403/404 pueden ser texto plano. Cualquier otro código o un 200 ilegible es
 *   incierto.
 *
 * El cliente es síncrono y no comparte estado entre llamadas (cada reserva
 * abre su propio socket), por lo que es seguro usarlo desde el servidor
 * multihilo de Crow (§7.3).
 */
class AsioQuotaClient : public IQuotaClient {
public:
    /**
     * @brief Construye el cliente.
     * @param baseUrl Base de users-api (p. ej. "http://localhost:18080").
     * @param timeout Deadline total de cada operación (STREAMING_QUOTA_TIMEOUT_MS).
     */
    explicit AsioQuotaClient(std::string baseUrl,
                             std::chrono::milliseconds timeout);

    /**
     * @brief Reserva (o compensa) cuota contra users-api (ver IQuotaClient).
     * @param userId Identificador del usuario.
     * @param deltaBytes Bytes a reservar (positivo) o liberar (negativo).
     * @return Resultado clasificado con las garantías de §7.2.
     */
    QuotaReservation reserve(const std::string& userId,
                             std::int64_t deltaBytes) override;

    /**
     * @brief Devuelve la URL base configurada para users-api.
     * @return Referencia a la URL conservada por el cliente.
     */
    [[nodiscard]] const std::string& baseUrl() const noexcept { return m_baseUrl; }

    /**
     * @brief Devuelve el deadline total de una solicitud de cuota.
     * @return Tiempo máximo configurado para la operación de red completa.
     */
    [[nodiscard]] std::chrono::milliseconds timeout() const noexcept {
        return m_timeout;
    }

private:
    std::string m_baseUrl;
    std::chrono::milliseconds m_timeout;
};

} // namespace tecflix::streaming
