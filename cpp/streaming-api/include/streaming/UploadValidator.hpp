#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

/**
 * @brief Categorías de rechazo de una solicitud de carga (Sección 4.3 de DIPT-24).
 *
 * Cada valor distinto de None se traduce a un código HTTP y a un nombre de
 * error JSON mediante httpStatusFor() y errorNameFor(), de modo que la ruta
 * HTTP no contiene la tabla de mapeo dispersa por su cuerpo.
 */
enum class UploadError {
    None = 0,               ///< Sin error: la solicitud superó todas las reglas.
    LengthRequired,         ///< Content-Length ausente o ilegible → 411.
    PayloadTooLarge,        ///< Cuerpo o archivo mayor que el límite D1 → 413.
    InvalidUserId,          ///< user_id fuera de la gramática → 400.
    InvalidMultipart,       ///< Cuerpo multipart ilegible o sin parte file válida → 400.
    UnsupportedExtension,   ///< Extensión fuera de la whitelist → 400.
};

/**
 * @brief Resultado del parseo de la parte "file" de un cuerpo multipart.
 *
 * El parseo es propio y defensivo: crow::multipart::message desreferencia sin
 * comprobar el parámetro `name` de Content-Disposition (ubiq. `params.find("name")->second`),
 * por lo que un cuerpo hostil con partes sin nombre podría provocar
 * comportamiento indefinido. Este parser marca como malformed las estructuras
 * ilegibles y la ruta las convierte en 400 invalid_multipart. Los bytes del
 * archivo se conservan sin conversión de texto.
 */
struct FilePartParse {
    bool malformed{false};        ///< Estructura ilegible → invalid_multipart.
    std::size_t filePartCount{0}; ///< Número de partes con name="file".
    std::string filename;         ///< filename de la primera parte file (puede ser vacío).
    std::string content;          ///< Bytes de la primera parte file.
};

/**
 * @brief Reglas de validación puras de una solicitud de carga (Sección 6).
 *
 * La clase no realiza E/S de red ni de disco: solo evalúa cadenas y tamaños
 * ya presentes en la petición, en el orden exacto de la Sección 6 (cada fallo
 * corta antes de producir efectos). Ningún método escribe archivos ni consume
 * cuota. La whitelist de extensiones es la constante kAllowedExtensions.
 */
class UploadValidator {
public:
    /// Extensiones admitidas para el archivo cargado (regla 5 de §6).
    static constexpr std::string_view kAllowedExtensions[] = {
        ".mp4", ".webm", ".mov", ".mkv"};

    /**
     * @brief Construye el validador con el límite máximo de bytes del archivo.
     * @param maxVideoBytes Límite D1 (STREAMING_MAX_VIDEO_BYTES), en bytes de archivo.
     */
    explicit UploadValidator(std::uint64_t maxVideoBytes);

    /**
     * @brief Comprueba la gramática del identificador de usuario (regla 3).
     *
     * 1–49 caracteres de la clase [A-Za-z0-9_-], el mismo criterio que
     * users-api. Crow no decodifica parámetros de ruta, por lo que '%', '/' o
     * espacios se rechazan aquí (no se admite URL-decoding).
     *
     * @param userId Identificador tomado de la ruta.
     * @return true si el identificador es válido.
     */
    static bool isValidUserId(std::string_view userId) noexcept;

    /**
     * @brief Extrae la extensión del filename en minúsculas (regla 5).
     *
     * Se toma todo tras el último punto del filename original; si no hay punto
     * el resultado es la cadena vacía (extensión no admitida).
     *
     * @param filename Nombre original del archivo (no se usa en disco).
     * @return Extensión con punto inicial en minúsculas, o vacía.
     */
    static std::string extractExtension(std::string_view filename);

    /**
     * @brief Comprueba una extensión contra la whitelist kAllowedExtensions.
     * @param extension Extensión con punto inicial, ya en minúsculas.
     * @return true si pertenece a la whitelist.
     */
    static bool isAllowedExtension(std::string_view extension) noexcept;

    /**
     * @brief Parsea el cuerpo multipart y localiza la parte "file".
     *
     * Reglas: se requiere Content-Type multipart/form-data con boundary; las
     * partes se delimitan por "--boundary" con terminador final "--boundary--".
     * Solo se cuenta la parte cuyo parámetro name es exactamente "file"; los
     * demás campos de formulario se ignoran. Los valores entrecomillados
     * respetan puntos y coma y escapes quoted-pair. Una estructura ilegible
     * marca malformed (→ 400) sin lanzar excepciones; los bytes no se tratan
     * como texto.
     *
     * @param contentType Valor de la cabecera Content-Type de la petición.
     * @param body Cuerpo completo de la petición (req.body de Crow).
     * @return Recuento, filename y contenido de la parte file.
     */
    static FilePartParse parseFilePart(std::string_view contentType, std::string_view body);

    /**
     * @brief Regla 1/2: presencia y magnitud del Content-Length.
     *
     * Ausente o ilegible → LengthRequired (411). Mayor que el límite D1 →
     * PayloadTooLarge (413). El Content-Length incluye el overhead del
     * multipart, por lo que actúa como cota superior conservadora; el límite
     * autoritativo sobre el archivo es checkFileSize() (regla 6).
     *
     * @param rawContentLength Valor literal de la cabecera (vacío si falta).
     * @return Categoría de error o None.
     */
    UploadError checkContentLength(std::string_view rawContentLength) const;

    /**
     * @brief Regla 3: formato del identificador de usuario.
     * @param userId Identificador tomado de la ruta.
     * @return InvalidUserId o None.
     */
    UploadError checkUserId(std::string_view userId) const;

    /**
     * @brief Regla 4: integridad de la parte file del multipart.
     *
     * Rechaza estructuras ilegibles, cero o varias partes "file", filename
     * vacío y archivos de 0 bytes.
     *
     * @param parsed Resultado de parseFilePart().
     * @return InvalidMultipart o None.
     */
    UploadError checkFilePart(const FilePartParse& parsed) const;

    /**
     * @brief Regla 5: pertenencia de la extensión a la whitelist.
     * @param filename Nombre original del archivo.
     * @return UnsupportedExtension o None.
     */
    UploadError checkExtension(std::string_view filename) const;

    /**
     * @brief Regla 6: límite D1 sobre el tamaño real del archivo.
     *
     * Es la comprobación autoritativa del límite (64 MiB por defecto): valida
     * el archivo ya parseado con independencia de lo que declare Content-Length.
     *
     * @param fileBytes Tamaño en bytes de la parte file.
     * @return PayloadTooLarge o None.
     */
    UploadError checkFileSize(std::uint64_t fileBytes) const;

    /// Límite D1 configurado (bytes de archivo).
    [[nodiscard]] std::uint64_t maxVideoBytes() const noexcept { return m_maxVideoBytes; }

    /**
     * @brief Convierte una categoría de error en su código HTTP (§4.3).
     * @param error Categoría de error.
     * @return 411, 413, 400 o 200 cuando no hay error.
     */
    static int httpStatusFor(UploadError error) noexcept;

    /**
     * @brief Convierte una categoría de error en su nombre JSON (§4.3).
     * @param error Categoría de error.
     * @return Cadena literal ("length_required", "payload_too_large", ...).
     */
    static const char* errorNameFor(UploadError error) noexcept;

    /**
     * @brief Convierte texto decimal en un recuento de bytes.
     *
     * Se descartan los espacios al inicio y al final; cualquier otro carácter
     * invalida el valor (se devuelve std::nullopt).
     *
     * @param text Texto a convertir.
     * @return El valor o std::nullopt si no es un número decimal válido.
     */
    static std::optional<std::uint64_t> parseByteCount(std::string_view text);

private:
    std::uint64_t m_maxVideoBytes;
};

} // namespace tecflix::streaming
