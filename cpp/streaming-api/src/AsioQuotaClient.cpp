#include "streaming/AsioQuotaClient.hpp"

#include "streaming/UploadValidator.hpp"

#include <asio.hpp>
#include <crow/json.h>

#include <array>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace tecflix::streaming {

namespace {

/// Prefijo de esquema soportado (users-api solo expone HTTP, sin TLS).
constexpr std::string_view kHttpPrefix = "http://";

/**
 * @brief URL base de users-api ya descompuesta en sus componentes.
 */
struct ParsedBaseUrl {
    std::string host;     ///< Hostname (sin corchetes en IPv6).
    std::string hostHeader; ///< Valor de Host, conservando corchetes para IPv6.
    std::string port;     ///< Puerto decimal en texto (1–65535).
    std::string basePath; ///< Ruta base sin barra final ("/" o "/prefijo").
};

/**
 * @brief Descompone la base de users-api (solo esquema http://).
 *
 * Acepta "http://host", "http://host:puerto", "http://host:puerto/ruta" y la
 * forma entre corchetes para IPv6 ("http://[::1]:18080"). Cualquier otro
 * esquema (https://, ftp://...), host vacío o puerto ilegible produce
 * std::nullopt: el llamador nunca emitirá una solicitud malformada.
 *
 * @param baseUrl Cadena configurada (USERS_API_BASE_URL).
 * @return Componentes parseados o std::nullopt si la URL no es válida.
 */
std::optional<ParsedBaseUrl> parseBaseUrl(const std::string& baseUrl) {
    if (!baseUrl.starts_with(kHttpPrefix)) {
        return std::nullopt;
    }
    const std::string_view remainder(baseUrl.data() + kHttpPrefix.size(),
                                     baseUrl.size() - kHttpPrefix.size());
    std::string_view authority = remainder;
    std::string basePath = "/";
    if (const std::size_t slash = remainder.find('/'); slash != std::string_view::npos) {
        authority = remainder.substr(0, slash);
        basePath = std::string(remainder.substr(slash));
    }
    if (authority.empty()) {
        return std::nullopt;
    }

    ParsedBaseUrl parsed;
    std::string_view portView = "80";
    if (authority.front() == '[') {
        const std::size_t closingBracket = authority.find(']');
        if (closingBracket == std::string_view::npos || closingBracket == 1) {
            return std::nullopt;
        }
        parsed.host = std::string(authority.substr(1, closingBracket - 1));
        parsed.hostHeader = "[" + parsed.host + "]";
        const std::string_view afterBracket = authority.substr(closingBracket + 1);
        if (!afterBracket.empty()) {
            if (afterBracket.front() != ':') {
                return std::nullopt;
            }
            portView = afterBracket.substr(1);
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        if (colon != std::string_view::npos) {
            parsed.host = std::string(authority.substr(0, colon));
            portView = authority.substr(colon + 1);
        } else {
            parsed.host = std::string(authority);
        }
        parsed.hostHeader = parsed.host;
    }
    if (parsed.host.empty() || portView.empty()) {
        return std::nullopt;
    }
    const auto portNumber = UploadValidator::parseByteCount(portView);
    if (!portNumber.has_value() || *portNumber < 1 || *portNumber > 65535) {
        return std::nullopt;
    }
    parsed.port = std::to_string(*portNumber);

    while (basePath.size() > 1 && basePath.back() == '/') {
        basePath.pop_back();
    }
    parsed.basePath = std::move(basePath);
    return parsed;
}

/**
 * @brief Estado incremental de la respuesta HTTP recibida de users-api.
 *
 * Se recalcula sobre el acumulado crudo tras cada bloque leído: solo se
 * considera completa una respuesta con cabeceras legibles y el cuerpo entero
 * según Content-Length (Crow siempre envía Content-Length, verificado en
 * http_connection.h de Crow v1.2.0) o, en su ausencia, hasta el cierre de la
 * conexión.
 */
struct HttpResponseState {
    bool headersComplete{false};   ///< Cabeceras (línea de estado + headers) legibles.
    bool malformed{false};         ///< Línea de estado ilegible → nunca se confirma.
    bool eofReached{false};        ///< El servidor cerró la conexión.
    bool hasContentLength{false};  ///< La respuesta incluyó Content-Length.
    bool complete{false};          ///< Cabeceras + cuerpo completos.
    std::uint64_t contentLength{0};///< Valor de Content-Length.
    int status{0};                 ///< Código HTTP de estado.
    std::size_t bodyStart{0};      ///< Offset del cuerpo tras "\r\n\r\n".
    std::string body;              ///< Cuerpo (recortado a Content-Length).
};

/**
 * @brief Parsea o actualiza el estado de la respuesta HTTP acumulada.
 *
 * Es un parser defensivo de una sola dirección: nunca lanza excepciones y una
 * estructura ilegible simplemente deja la respuesta incompleta, lo que la
 * clasifica después como incierta (clase B) en lugar de aceptarla a ciegas.
 *
 * @param raw Acumulado crudo de bytes recibidos hasta el momento.
 * @param eofReached true si el servidor cerró la conexión en este bloque.
 * @param state Estado a actualizar en el lugar.
 */
void parseHttpResponse(const std::string& raw, bool eofReached,
                       HttpResponseState& state) {
    state.eofReached = eofReached;

    if (!state.headersComplete) {
        const std::size_t headerEnd = raw.find("\r\n\r\n");
        if (headerEnd == std::string::npos) {
            state.complete = false;
            return;
        }
        const std::string_view headers(raw.data(), headerEnd);
        const std::size_t firstLineEnd = headers.find("\r\n");
        const std::string_view statusLine =
            headers.substr(0, firstLineEnd == std::string_view::npos ? headers.size()
                                                                    : firstLineEnd);
        const std::size_t firstSpace = statusLine.find(' ');
        if (!statusLine.starts_with("HTTP/1.") || firstSpace == std::string_view::npos) {
            state.malformed = true;
            state.complete = false;
            return;
        }
        const std::string_view codeText = statusLine.substr(firstSpace + 1);
        const std::size_t digitCount =
            codeText.find_first_not_of("0123456789");
        const std::string_view digits =
            codeText.substr(0, digitCount == std::string_view::npos ? codeText.size()
                                                                   : digitCount);
        const auto statusCode = UploadValidator::parseByteCount(digits);
        if (!statusCode.has_value() || *statusCode < 100 || *statusCode > 999) {
            state.malformed = true;
            state.complete = false;
            return;
        }
        state.status = static_cast<int>(*statusCode);

        // Cabeceras: Content-Length gobierna la completitud del cuerpo.
        std::size_t lineStart =
            (firstLineEnd == std::string_view::npos) ? headers.size() : firstLineEnd + 2;
        while (lineStart < headers.size()) {
            const std::size_t lineEnd = headers.find("\r\n", lineStart);
            const std::string_view line = headers.substr(
                lineStart,
                (lineEnd == std::string_view::npos ? headers.size() : lineEnd) -
                    lineStart);
            if (const std::size_t colon = line.find(':');
                colon != std::string_view::npos) {
                std::string_view key = line.substr(0, colon);
                while (!key.empty() && (key.front() == ' ' || key.front() == '\t')) {
                    key.remove_prefix(1);
                }
                while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) {
                    key.remove_suffix(1);
                }
                std::string loweredKey;
                loweredKey.reserve(key.size());
                for (const unsigned char character : key) {
                    loweredKey.push_back(
                        static_cast<char>(std::tolower(character)));
                }
                std::string_view value = line.substr(colon + 1);
                while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) {
                    value.remove_prefix(1);
                }
                while (!value.empty() && (value.back() == ' ' || value.back() == '\t')) {
                    value.remove_suffix(1);
                }
                if (loweredKey == "content-length") {
                    if (const auto parsed = UploadValidator::parseByteCount(value)) {
                        state.hasContentLength = true;
                        state.contentLength = *parsed;
                    }
                }
            }
            if (lineEnd == std::string_view::npos) {
                break;
            }
            lineStart = lineEnd + 2;
        }

        state.bodyStart = headerEnd + 4;
        state.headersComplete = true;
    }

    const std::size_t availableBytes =
        raw.size() >= state.bodyStart ? raw.size() - state.bodyStart : 0;
    if (state.hasContentLength) {
        if (availableBytes >= state.contentLength) {
            state.body.assign(raw, state.bodyStart,
                              static_cast<std::size_t>(state.contentLength));
            state.complete = true;
        } else {
            state.body.assign(raw, state.bodyStart, availableBytes);
            state.complete = false;
        }
    } else if (eofReached) {
        // Sin Content-Length el cuerpo se delimita con el cierre (Crow sí lo
        // envía siempre; esta rama es una red de seguridad para servidores
        // atípicos, y solo se acepta con cierre explícito de la conexión).
        state.body.assign(raw, state.bodyStart, availableBytes);
        state.complete = true;
    } else {
        state.body.clear();
        state.complete = false;
    }
}

/**
 * @brief Fase de la operación en curso (para clasificar clase A / clase B).
 *
 * Un fallo antes de haber enviado la solicitud completa (resolución, conexión
 * o escritura incompleta) es Clase A: users-api jamás la procesó. Un fallo
 * durante la recepción es Clase B: la solicitud ya se envió y el estado de la
 * cuota es incierto (Sección 7.2 de DIPT-24).
 */
enum class RequestPhase { Resolving, Connecting, Sending, Receiving };

/**
 * @brief Ejecuta la sesión HTTP completa (resolver → conectar → enviar → leer).
 *
 * Se implementa como corrutina de C++20 sobre Asio con un único deadline
 * (timer compartido) que cancela la operación pendiente al vencer; la
 * clasificación posterior se basa en la fase alcanzada y en si la solicitud
 * llegó a enviarse por completo. Cualquier excepción se captura dentro de la
 * corrutina para que nunca escape al co_spawn con token detached.
 *
 * @param resolver Resolvedor compartido (vive en el ámbito de reserve()).
 * @param socket Socket compartido (vive en el ámbito de reserve()).
 * @param timer Deadline que cancela la operación al vencer.
 * @param phase Salida: fase alcanzada al final de la sesión.
 * @param requestFullySent Salida: true solo si async_write completó íntegro.
 * @param response Salida: estado incremental de la respuesta.
 * @param raw Acumulado crudo de la respuesta (para reparsear con EOF final).
 * @param transportError Salida: descripción del fallo de transporte.
 * @param host Host destino.
 * @param port Puerto destino.
 * @param request Petición HTTP completa a enviar.
 * @return Corrutina void; el resultado se extrae de los parámetros de salida.
 */
asio::awaitable<void> runQuotaRequest(asio::ip::tcp::resolver& resolver,
                                      asio::ip::tcp::socket& socket,
                                      asio::steady_timer& timer,
                                      RequestPhase& phase,
                                      bool& requestFullySent,
                                      HttpResponseState& response,
                                      std::string& raw,
                                      std::string& transportError,
                                      std::string host,
                                      std::string port,
                                      std::string request) {
    try {
        phase = RequestPhase::Resolving;
        const auto endpoints =
            co_await resolver.async_resolve(host, port, asio::use_awaitable);
        phase = RequestPhase::Connecting;
        co_await asio::async_connect(socket, endpoints, asio::use_awaitable);
        phase = RequestPhase::Sending;
        co_await asio::async_write(socket, asio::buffer(request), asio::use_awaitable);
        // Solo en este punto la solicitud quedó enviada por completo.
        requestFullySent = true;
        phase = RequestPhase::Receiving;

        std::array<char, 4096> buffer{};
        for (;;) {
            const std::size_t bytesRead = co_await socket.async_read_some(
                asio::buffer(buffer), asio::use_awaitable);
            raw.append(buffer.data(), bytesRead);
            parseHttpResponse(raw, false, response);
            if (response.complete) {
                break;
            }
        }
    } catch (const std::system_error& error) {
        if (error.code() == asio::error::eof) {
            response.eofReached = true;
        }
        transportError = error.what();
    } catch (const std::exception& error) {
        transportError = error.what();
    }
    // Se retira el deadline para que io_context no permanezca activo; su
    // handler en colado se ejecuta con operation_aborted y no hace nada.
    timer.cancel();
    co_return;
}

/**
 * @brief Extrae available_bytes del cuerpo JSON de users-api (mejor esfuerzo).
 *
 * Solo el 200 de users-api lo incluye (el 403 de users-api no lo envía: ver
 * §4.3 y limitaciones del reporte). El cuerpo 200 ya se validó como objeto JSON;
 * si falta el campo o tiene un tipo distinto de número, simplemente no se
 * informa el valor disponible. crow::json solo se usa aquí, dentro de la
 * implementación.
 *
 * @param body Cuerpo JSON de la respuesta.
 * @return Valor o std::nullopt si el campo falta o el JSON es ilegible.
 */
std::optional<std::uint64_t> extractAvailableBytes(const std::string& body) {
    try {
        const crow::json::rvalue json = crow::json::load(body);
        if (!json || json.t() != crow::json::type::Object ||
            !json.has("available_bytes")) {
            return std::nullopt;
        }
        const crow::json::rvalue value = json["available_bytes"];
        if (value.t() != crow::json::type::Number) {
            return std::nullopt;
        }
        const std::int64_t bytes = value.i();
        if (bytes < 0) {
            return std::nullopt;
        }
        return static_cast<std::uint64_t>(bytes);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

/**
 * @brief Comprueba que el cuerpo de una respuesta 200 sea un objeto JSON legible.
 * @param body Cuerpo recibido de users-api.
 * @return true si el cuerpo contiene un objeto JSON completo.
 */
bool isJsonObject(const std::string& body) {
    try {
        const crow::json::rvalue json = crow::json::load(body);
        return json && json.t() == crow::json::type::Object;
    } catch (const std::exception&) {
        return false;
    }
}

} // namespace

AsioQuotaClient::AsioQuotaClient(std::string baseUrl,
                                 std::chrono::milliseconds timeout)
    : m_baseUrl(std::move(baseUrl)), m_timeout(timeout) {
}

QuotaReservation AsioQuotaClient::reserve(const std::string& userId,
                                          std::int64_t deltaBytes) {
    QuotaReservation result;

    // Defensa en profundidad: la capa de ruta ya validó el user_id; si aquí
    // llegara uno ilegible jamás se emite la petición (sin solicitud no hay
    // reserva: clase A documentada en §7.2).
    if (!UploadValidator::isValidUserId(userId)) {
        result.status = QuotaReservationStatus::ConnectionFailed;
        result.message =
            "The user_id failed the grammar check: the quota request was never "
            "sent, so no reservation exists.";
        return result;
    }

    const std::optional<ParsedBaseUrl> url = parseBaseUrl(m_baseUrl);
    if (!url.has_value()) {
        result.status = QuotaReservationStatus::ConnectionFailed;
        result.message =
            "USERS_API_BASE_URL is not a valid http:// URL: the quota request "
            "was never sent, so no reservation exists.";
        return result;
    }

    const std::string requestTarget =
        (url->basePath == "/" ? std::string{} : url->basePath) + "/users/" +
        userId + "/quota";
    const std::string requestBody =
        "{\"delta_bytes\":" + std::to_string(deltaBytes) + "}";
    const std::string hostHeader =
        url->hostHeader + (url->port == "80" ? std::string{} : ":" + url->port);
    std::string request =
        "PATCH " + requestTarget + " HTTP/1.1\r\n" +
        "Host: " + hostHeader + "\r\n" +
        "User-Agent: tecflix-streaming-api\r\n" +
        "Accept: application/json\r\n" +
        "Content-Type: application/json\r\n" +
        "Content-Length: " + std::to_string(requestBody.size()) + "\r\n" +
        "Connection: close\r\n" +
        "\r\n" + requestBody;

    asio::io_context io;
    asio::ip::tcp::resolver resolver(io);
    asio::ip::tcp::socket socket(io);
    asio::steady_timer timer(io);
    timer.expires_after(m_timeout);

    RequestPhase phase = RequestPhase::Resolving;
    bool requestFullySent = false;
    HttpResponseState response;
    std::string raw;
    std::string transportError;

    // Deadline único por operación: al vencer cancela la operación de red en
    // curso; la fase alcanzada decide entre clase A (antes de enviar por
    // completo) y clase B (después), según §7.2.
    timer.async_wait([&](asio::error_code error) {
        if (!error) {
            resolver.cancel();
            asio::error_code ignored;
            socket.cancel(ignored);
        }
    });

    asio::co_spawn(
        io,
        [&]() -> asio::awaitable<void> {
            return runQuotaRequest(resolver, socket, timer, phase,
                                   requestFullySent, response, raw,
                                   transportError, url->host, url->port,
                                   std::move(request));
        },
        asio::detached);
    io.run();

    // Reparse final: el bucle pudo terminar con EOF pendiente de considerar.
    parseHttpResponse(raw, response.eofReached, response);

    if (response.complete &&
        (response.status == 200 || response.status == 403 ||
         response.status == 404)) {
        if (response.status == 200) {
            if (!isJsonObject(response.body)) {
                result.status = QuotaReservationStatus::Uncertain;
                result.message =
                    "users-api returned HTTP 200 but its response body was not a "
                    "readable JSON object; the reservation state is UNCERTAIN and "
                    "no reversal is asserted.";
                return result;
            }
            result.status = QuotaReservationStatus::Applied;
            result.availableBytes = extractAvailableBytes(response.body);
            result.message = "users-api applied the quota reservation.";
            return result;
        }
        if (response.status == 403) {
            result.status = QuotaReservationStatus::InsufficientQuota;
            result.availableBytes = extractAvailableBytes(response.body);
            result.message =
                "users-api confirmed that the quota reservation was NOT applied "
                "(insufficient quota).";
            return result;
        }
        result.status = QuotaReservationStatus::UserNotFound;
        result.message =
            "users-api confirmed that the quota reservation was NOT applied "
            "(user not found).";
        return result;
    }

    // Sin confirmación completa y legible de 200/403/404.
    if (!requestFullySent) {
        // Clase A: la solicitud nunca se envió por completo (fallo de DNS,
        // rechazo/conexión, escritura incompleta o corte antes de completarla).
        result.status = QuotaReservationStatus::ConnectionFailed;
        result.message =
            "the quota request was never fully sent to users-api (" +
            transportError + "); no reservation was made.";
        return result;
    }

    // Clase B: la solicitud se envió íntegra y no llegó confirmación.
    // §7.2/§7.5: el estado de la cuota es incierto y NO se afirma reversión
    // en ninguna dirección (ni "aplicada" ni "revertida").
    result.status = QuotaReservationStatus::Uncertain;
    if (!transportError.empty()) {
        result.message =
            "the quota request was fully sent but no complete response was "
            "received (" +
            transportError +
            "); the reservation state is UNCERTAIN and no reversal is asserted.";
    } else if (response.malformed) {
        result.message =
            "the quota request was fully sent but the response status line was "
            "unreadable; the reservation state is UNCERTAIN and no reversal is "
            "asserted.";
    } else if (response.headersComplete) {
        result.message =
            "the quota request was fully sent but users-api responded with "
            "status " +
            std::to_string(response.status) +
            " which is not a confirmation; the reservation state is UNCERTAIN "
            "and no reversal is asserted.";
    } else {
        result.message =
            "the quota request was fully sent but the response was truncated "
            "or missing; the reservation state is UNCERTAIN and no reversal "
            "is asserted.";
    }
    return result;
}

} // namespace tecflix::streaming
