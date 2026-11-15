#pragma once

#include <optional>
#include <string>
#include <vector>

struct Video {
    std::string id;
    std::string titulo;
    std::string autor;
    int duracion = 0;
    std::string fecha_carga;
    std::string tema;
    std::vector<std::string> etiquetas;
    std::string estado_acceso;
    std::optional<std::string> url_stream;
};

struct CreateVideoInput {
    std::string titulo;
    std::string autor;
    int duracion = 0;
    std::string tema;
    std::vector<std::string> etiquetas;
    std::string estado_acceso;
    std::optional<std::string> url_stream;
};

struct UpdateVideoInput {
    std::optional<std::string> titulo;
    std::optional<std::string> tema;
    std::optional<std::string> estado_acceso;
    std::optional<std::vector<std::string>> etiquetas;
    std::optional<std::string> url_stream;
};

struct CatalogQuery {
    std::string user;
    int page = 1;
    int limit = 10;
    std::string sortBy = "fecha_carga";
    int sortDir = -1; // 1 = asc, -1 = desc
};

struct PaginatedVideos {
    int page = 1;
    int limit = 10;
    long long total = 0;
    long long total_pages = 0;
    std::vector<Video> videos;
};

template <typename T>
struct ServiceResult {
    int status_code = 200;
    std::optional<T> data;
    std::string error;

    bool ok() const { return status_code >= 200 && status_code < 300; }

    static ServiceResult<T> success(T value, int code = 200) {
        return ServiceResult<T>{code, std::move(value), ""};
    }

    static ServiceResult<T> failure(int code, std::string msg) {
        return ServiceResult<T>{code, std::nullopt, std::move(msg)};
    }
};