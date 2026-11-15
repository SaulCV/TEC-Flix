#include "VideoValidator.hpp"
#include <cctype>

bool VideoValidator::isValidObjectId(const std::string& id) {
    if (id.size() != 24) return false;
    for (unsigned char c : id) {
        if (!std::isxdigit(c)) return false;
    }
    return true;
}

std::optional<std::string> VideoValidator::normalizeAccessState(const std::string& raw) {
    if (raw == "publico" || raw == "público") return "público";
    if (raw == "privado") return "privado";
    return std::nullopt;
}

bool VideoValidator::isValidSortField(const std::string& field) {
    return field == "titulo" || field == "autor" || field == "fecha_carga";
}

std::optional<int> VideoValidator::parseSortDirection(const std::string& order) {
    if (order == "asc" || order == "1") return 1;
    if (order == "desc" || order == "-1") return -1;
    return std::nullopt;
}

std::optional<std::string> VideoValidator::validateCreateInput(CreateVideoInput& input) {
    if (input.titulo.empty() || input.autor.empty() || input.tema.empty() || input.duracion <= 0) {
        return "Fields cannot be empty and duracion must be > 0";
    }
    auto normalized = normalizeAccessState(input.estado_acceso);
    if (!normalized) {
        return "estado_acceso must be publico or privado";
    }
    input.estado_acceso = *normalized;
    return std::nullopt;
}

std::optional<std::string> VideoValidator::validateUpdateInput(UpdateVideoInput& input) {
    bool hasAny = false;

    if (input.titulo.has_value()) {
        if (input.titulo->empty()) return "Invalid titulo";
        hasAny = true;
    }
    if (input.tema.has_value()) {
        if (input.tema->empty()) return "Invalid tema";
        hasAny = true;
    }
    if (input.estado_acceso.has_value()) {
        auto normalized = normalizeAccessState(*input.estado_acceso);
        if (!normalized) return "estado_acceso must be publico or privado";
        input.estado_acceso = *normalized;
        hasAny = true;
    }
    if (input.etiquetas.has_value()) {
        hasAny = true;
    }
    if (input.url_stream.has_value()) {
        if (input.url_stream->empty()) return "Invalid url_stream";
        hasAny = true;
    }

    if (!hasAny) {
        return "No valid updatable fields provided";
    }
    return std::nullopt;
}