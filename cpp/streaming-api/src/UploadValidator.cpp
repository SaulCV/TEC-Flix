#include "streaming/UploadValidator.hpp"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <system_error>

namespace tecflix::streaming {

namespace {

/**
 * @brief Compara dos cadenas ignorando mayúsculas/minúsculas.
 * @param left Primera cadena.
 * @param right Segunda cadena.
 * @return true si coinciden sin distinguir mayúsculas.
 */
bool equalsIgnoreCase(std::string_view left, std::string_view right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        const auto leftChar = static_cast<unsigned char>(left[index]);
        const auto rightChar = static_cast<unsigned char>(right[index]);
        if (std::tolower(leftChar) != std::tolower(rightChar)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Convierte una cadena a minúsculas.
 * @param text Cadena de entrada.
 * @return Nueva cadena en minúsculas.
 */
std::string toLower(std::string_view text) {
    std::string lowered;
    lowered.reserve(text.size());
    for (const unsigned char character : text) {
        lowered.push_back(static_cast<char>(std::tolower(character)));
    }
    return lowered;
}

/**
 * @brief Elimina los espacios de los extremos de una cadena.
 * @param text Cadena de entrada.
 * @return Subcadena sin espacios al inicio ni al final.
 */
std::string_view trimSpaces(std::string_view text) noexcept {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return {};
    }
    const std::size_t last = text.find_last_not_of(" \t");
    return text.substr(first, last - first + 1);
}

/**
 * @brief Extrae el media type (sin parámetros) de un Content-Type.
 * @param contentType Valor de la cabecera.
 * @return Subcadena hasta el primer ';' recortada, en minúsculas.
 */
std::string_view mediaTypeOf(std::string_view contentType) noexcept {
    const std::size_t semicolon = contentType.find(';');
    return trimSpaces(contentType.substr(0, semicolon));
}

/**
 * @brief Extrae un parámetro (boundary, name, filename...) de un header.
 *
 * El separador solo se reconoce fuera de comillas; los escapes quoted-pair se
 * decodifican y las comillas o escapes incompletos invalidan el header.
 *
 * @param header Valor completo del header (p. ej. Content-Disposition).
 * @param key Clave del parámetro a buscar.
 * @return Valor decodificado o std::nullopt si falta o el header es inválido.
 */
std::optional<std::string> extractParameter(std::string_view header,
                                            std::string_view key) {
    std::optional<std::string> requestedValue;
    std::size_t position = 0;

    while (position < header.size()) {
        while (position < header.size() &&
               (header[position] == ';' || header[position] == ' ' ||
                header[position] == '\t')) {
            ++position;
        }
        if (position == header.size()) {
            break;
        }

        const std::size_t keyStart = position;
        while (position < header.size() && header[position] != '=' &&
               header[position] != ';') {
            ++position;
        }
        const std::string_view parameterKey =
            trimSpaces(header.substr(keyStart, position - keyStart));
        if (position == header.size() || header[position] == ';') {
            // El primer elemento (p. ej. "form-data") no lleva '='.
            continue;
        }
        ++position;
        while (position < header.size() &&
               (header[position] == ' ' || header[position] == '\t')) {
            ++position;
        }

        std::string value;
        if (position < header.size() && header[position] == '"') {
            ++position;
            bool closed = false;
            while (position < header.size()) {
                const char character = header[position++];
                if (character == '\\') {
                    if (position == header.size()) {
                        return std::nullopt;
                    }
                    value.push_back(header[position++]);
                } else if (character == '"') {
                    closed = true;
                    break;
                } else {
                    value.push_back(character);
                }
            }
            if (!closed) {
                return std::nullopt;
            }
            while (position < header.size() &&
                   (header[position] == ' ' || header[position] == '\t')) {
                ++position;
            }
            if (position < header.size() && header[position] != ';') {
                return std::nullopt;
            }
        } else {
            const std::size_t valueStart = position;
            while (position < header.size() && header[position] != ';') {
                ++position;
            }
            value = std::string(trimSpaces(header.substr(valueStart,
                                                         position - valueStart)));
        }

        if (equalsIgnoreCase(parameterKey, key) && !requestedValue.has_value()) {
            requestedValue = std::move(value);
        }
        if (position < header.size() && header[position] == ';') {
            ++position;
        }
    }
    return requestedValue;
}

/**
 * @brief Extrae el boundary de un Content-Type multipart.
 * @param contentType Valor de la cabecera Content-Type.
 * @return El boundary, o std::nullopt si el media type no es
 *         multipart/form-data o el boundary falta o está vacío.
 */
std::optional<std::string> extractBoundary(std::string_view contentType) {
    if (!equalsIgnoreCase(mediaTypeOf(contentType), "multipart/form-data")) {
        return std::nullopt;
    }
    const std::optional<std::string> boundary =
        extractParameter(contentType, "boundary");
    if (!boundary.has_value() || boundary->empty()) {
        return std::nullopt;
    }
    return boundary;
}

std::size_t findPartDelimiter(std::string_view body, std::string_view delimiter) {
    std::size_t searchPosition = 0;
    while (true) {
        const std::size_t candidate = body.find(delimiter, searchPosition);
        if (candidate == std::string_view::npos) {
            return candidate;
        }
        const std::size_t suffixPosition = candidate + delimiter.size();
        const std::string_view suffix = body.substr(suffixPosition);
        // El prefijo puede aparecer en bytes del archivo; solo cuenta como
        // límite MIME si lo sigue CRLF o el cierre "--".
        if (suffix.starts_with("\r\n") || suffix == "--" ||
            suffix.starts_with("--\r\n")) {
            return candidate;
        }
        searchPosition = candidate + 1;
    }
}

} // namespace

UploadValidator::UploadValidator(std::uint64_t maxVideoBytes)
    : m_maxVideoBytes(maxVideoBytes) {
}

bool UploadValidator::isValidUserId(std::string_view userId) noexcept {
    if (userId.empty() || userId.size() > 49) {
        return false;
    }
    for (const unsigned char character : userId) {
        const bool alphanumeric =
            (character >= 'A' && character <= 'Z') ||
            (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9');
        if (!alphanumeric && character != '_' && character != '-') {
            return false;
        }
    }
    return true;
}

std::string UploadValidator::extractExtension(std::string_view filename) {
    const std::size_t lastDot = filename.find_last_of('.');
    if (lastDot == std::string_view::npos) {
        return {};
    }
    return toLower(filename.substr(lastDot));
}

bool UploadValidator::isAllowedExtension(std::string_view extension) noexcept {
    return std::any_of(std::begin(kAllowedExtensions), std::end(kAllowedExtensions),
                       [extension](std::string_view allowed) {
                           return allowed == extension;
                       });
}

FilePartParse UploadValidator::parseFilePart(std::string_view contentType,
                                             std::string_view body) {
    FilePartParse result;

    const std::optional<std::string> boundary = extractBoundary(contentType);
    if (!boundary.has_value()) {
        result.malformed = true;
        return result;
    }

    const std::string delimiter = "--" + *boundary;
    // Algunos clientes anteponen un CRLF de preámbulo; se tolera.
    if (body.starts_with("\r\n")) {
        body.remove_prefix(2);
    }
    if (!body.starts_with(delimiter)) {
        result.malformed = true;
        return result;
    }
    body.remove_prefix(delimiter.size());

    const std::string terminator = "\r\n" + delimiter;
    while (true) {
        if (body.starts_with("--")) {
            // Terminador final "--boundary--": fin del mensaje.
            break;
        }
        if (!body.starts_with("\r\n")) {
            result.malformed = true;
            return result;
        }
        body.remove_prefix(2);

        const std::size_t end = findPartDelimiter(body, terminator);
        if (end == std::string_view::npos) {
            result.malformed = true;
            return result;
        }
        const std::string_view section = body.substr(0, end);
        body.remove_prefix(end + terminator.size());

        const std::size_t headerEnd = section.find("\r\n\r\n");
        if (headerEnd == std::string_view::npos) {
            result.malformed = true;
            return result;
        }
        const std::string_view headers = section.substr(0, headerEnd);
        const std::string_view content = section.substr(headerEnd + 4);

        // Se localiza el Content-Disposition de la parte; las partes sin una
        // cabecera o sin parámetro name no pueden identificarse como "file" y
        // se ignoran como campos de formulario (la parte file ausente se
        // rechaza después con InvalidMultipart, mismo resultado: 400).
        std::string_view disposition;
        std::size_t lineStart = 0;
        while (lineStart <= headers.size()) {
            const std::size_t lineEnd = headers.find("\r\n", lineStart);
            const std::string_view line = headers.substr(
                lineStart, (lineEnd == std::string_view::npos ? headers.size() : lineEnd) -
                               lineStart);
            const std::size_t colon = line.find(':');
            if (colon != std::string_view::npos &&
                equalsIgnoreCase(trimSpaces(line.substr(0, colon)), "Content-Disposition")) {
                disposition = trimSpaces(line.substr(colon + 1));
                break;
            }
            if (lineEnd == std::string_view::npos) {
                break;
            }
            lineStart = lineEnd + 2;
        }

        if (disposition.empty()) {
            continue;
        }
        const std::optional<std::string> name =
            extractParameter(disposition, "name");
        if (!name.has_value() || *name != "file") {
            continue;
        }

        ++result.filePartCount;
        if (result.filePartCount == 1) {
            result.filename =
                extractParameter(disposition, "filename").value_or("");
            result.content.assign(content);
        }
    }

    return result;
}

std::optional<std::uint64_t> UploadValidator::parseByteCount(std::string_view text) {
    const std::size_t first = text.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t last = text.find_last_not_of(" \t");
    text = text.substr(first, last - first + 1);
    std::uint64_t value = 0;
    const auto [end, error] =
        std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size()) {
        return std::nullopt;
    }
    return value;
}

UploadError UploadValidator::checkContentLength(std::string_view rawContentLength) const {
    const std::optional<std::uint64_t> declared = parseByteCount(rawContentLength);
    if (!declared.has_value()) {
        // Ausente o ilegible: Crow no expone la cabecera en ese caso y una
        // cabecera no numérica jamás llega al handler (parser HTTP la rechaza).
        return UploadError::LengthRequired;
    }
    if (*declared > m_maxVideoBytes) {
        return UploadError::PayloadTooLarge;
    }
    return UploadError::None;
}

UploadError UploadValidator::checkUserId(std::string_view userId) const {
    return isValidUserId(userId) ? UploadError::None : UploadError::InvalidUserId;
}

UploadError UploadValidator::checkFilePart(const FilePartParse& parsed) const {
    if (parsed.malformed || parsed.filePartCount != 1 || parsed.filename.empty() ||
        parsed.content.empty()) {
        return UploadError::InvalidMultipart;
    }
    return UploadError::None;
}

UploadError UploadValidator::checkExtension(std::string_view filename) const {
    return isAllowedExtension(extractExtension(filename)) ? UploadError::None
                                                          : UploadError::UnsupportedExtension;
}

UploadError UploadValidator::checkFileSize(std::uint64_t fileBytes) const {
    return fileBytes > m_maxVideoBytes ? UploadError::PayloadTooLarge : UploadError::None;
}

int UploadValidator::httpStatusFor(UploadError error) noexcept {
    switch (error) {
        case UploadError::None:
            return 200;
        case UploadError::LengthRequired:
            return 411;
        case UploadError::PayloadTooLarge:
            return 413;
        case UploadError::InvalidUserId:
        case UploadError::InvalidMultipart:
        case UploadError::UnsupportedExtension:
            return 400;
    }
    return 400;
}

const char* UploadValidator::errorNameFor(UploadError error) noexcept {
    switch (error) {
        case UploadError::None:
            return "none";
        case UploadError::LengthRequired:
            return "length_required";
        case UploadError::PayloadTooLarge:
            return "payload_too_large";
        case UploadError::InvalidUserId:
            return "invalid_user_id";
        case UploadError::InvalidMultipart:
            return "invalid_multipart";
        case UploadError::UnsupportedExtension:
            return "unsupported_extension";
    }
    return "invalid_multipart";
}

} // namespace tecflix::streaming
