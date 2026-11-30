#include "MongoVideoRepository.hpp"

#include <bsoncxx/builder/stream/array.hpp>
#include <bsoncxx/builder/stream/document.hpp>
#include <bsoncxx/builder/stream/helpers.hpp>
#include <bsoncxx/oid.hpp>
#include <bsoncxx/types.hpp>
#include <mongocxx/client.hpp>
#include <mongocxx/options/find.hpp>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <mongocxx/options/index.hpp>
#include <mongocxx/pipeline.hpp>
#include <cstdint>
using bsoncxx::builder::stream::close_array;
using bsoncxx::builder::stream::close_document;
using bsoncxx::builder::stream::document;
using bsoncxx::builder::stream::finalize;
using bsoncxx::builder::stream::open_array;
using bsoncxx::builder::stream::open_document;

namespace {
Video documentToVideo(bsoncxx::document::view doc) {
    Video v;
    if (doc["_id"] && doc["_id"].type() == bsoncxx::type::k_oid) {
        v.id = doc["_id"].get_oid().value.to_string();
    }
    if (doc["titulo"] && doc["titulo"].type() == bsoncxx::type::k_string) {
        v.titulo = std::string(doc["titulo"].get_string().value);
    }
    if (doc["autor"] && doc["autor"].type() == bsoncxx::type::k_string) {
        v.autor = std::string(doc["autor"].get_string().value);
    }
    if (doc["tema"] && doc["tema"].type() == bsoncxx::type::k_string) {
        v.tema = std::string(doc["tema"].get_string().value);
    }
    if (doc["estado_acceso"] && doc["estado_acceso"].type() == bsoncxx::type::k_string) {
        v.estado_acceso = std::string(doc["estado_acceso"].get_string().value);
    }
    if (doc["url_stream"] && doc["url_stream"].type() == bsoncxx::type::k_string) {
        v.url_stream = std::string(doc["url_stream"].get_string().value);
    }

    if (doc["duracion"]) {
        if (doc["duracion"].type() == bsoncxx::type::k_int32) {
            v.duracion = doc["duracion"].get_int32().value;
        } else if (doc["duracion"].type() == bsoncxx::type::k_int64) {
            v.duracion = static_cast<int>(doc["duracion"].get_int64().value);
        } else if (doc["duracion"].type() == bsoncxx::type::k_double) {
            v.duracion = static_cast<int>(doc["duracion"].get_double().value);
        }
    }

    if (doc["fecha_carga"]) {
        if (doc["fecha_carga"].type() == bsoncxx::type::k_date) {
            auto millis = doc["fecha_carga"].get_date().value;
            std::time_t tt = std::chrono::duration_cast<std::chrono::seconds>(millis).count();
            std::tm tm_utc{};
#ifdef _WIN32
            gmtime_s(&tm_utc, &tt);
#else
            gmtime_r(&tt, &tm_utc);
#endif
            std::ostringstream oss;
            oss << std::put_time(&tm_utc, "%Y-%m-%dT%H:%M:%SZ");
            v.fecha_carga = oss.str();
        } else if (doc["fecha_carga"].type() == bsoncxx::type::k_string) {
            v.fecha_carga = std::string(doc["fecha_carga"].get_string().value);
        }
    }

    if (doc["etiquetas"] && doc["etiquetas"].type() == bsoncxx::type::k_array) {
        for (const auto& elem : doc["etiquetas"].get_array().value) {
            if (elem.type() == bsoncxx::type::k_string) {
                v.etiquetas.emplace_back(elem.get_string().value);
            }
        }
    }

    return v;
}
} // namespace

MongoVideoRepository::MongoVideoRepository(mongocxx::pool& pool, std::string dbName, std::string collectionName)
    : pool_(pool), dbName_(std::move(dbName)), collectionName_(std::move(collectionName)) {}

//Primer cambio de Performance cuatro indices compuestos
void MongoVideoRepository::ensureIndexes() {
    try {
        auto client = pool_.acquire();
        auto col = (*client)[dbName_][collectionName_];

        mongocxx::options::index opts{};
        opts.background(true);

        // Índices compuestos ESR (Equality -> Sort) para cubrir filtro + ordenamiento
        col.create_index(document{} << "estado_acceso" << 1 << "fecha_carga" << -1 << finalize, opts);
        col.create_index(document{} << "estado_acceso" << 1 << "titulo" << 1 << finalize, opts);
        col.create_index(document{} << "autor" << 1 << "fecha_carga" << -1 << finalize, opts);
        col.create_index(document{} << "autor" << 1 << "titulo" << 1 << finalize, opts);
    } catch (const std::exception& e) {
        std::cerr << "[WARN] No se pudieron crear indices iniciales: " << e.what() << std::endl;
    }
}

bool MongoVideoRepository::ping() {
    auto client = pool_.acquire();
    (*client)["admin"].run_command(document{} << "ping" << 1 << finalize);
    return true;
}

PaginatedVideos MongoVideoRepository::findCatalog(const CatalogQuery& query) {
    auto client = pool_.acquire();
    auto col = (*client)[dbName_][collectionName_];

    bsoncxx::document::value filter = query.user.empty()
        ? (document{} << "estado_acceso" << "público" << finalize)
        : (document{} << "$or" << open_array
                      << open_document << "estado_acceso" << "público" << close_document
                      << open_document << "autor" << query.user << close_document
                      << close_array << finalize);

    const std::int64_t skip = static_cast<std::int64_t>(query.page - 1) * query.limit;
    const std::int64_t limit = static_cast<std::int64_t>(query.limit);

    // Pipeline único con $facet: ejecuta conteo total y página ordenada en 1 solo round-trip
    mongocxx::pipeline pipe;
    pipe.match(filter.view());

    auto facetDoc = document{}
    << "metadata" << open_array
        << open_document << "$count" << "total" << close_document
    << close_array
    << "data" << open_array
        << open_document << "$sort" << open_document << query.sortBy << static_cast<std::int32_t>(query.sortDir) << close_document << close_document
        << open_document << "$skip" << skip << close_document
        << open_document << "$limit" << limit << close_document
    << close_array
    << finalize;

    pipe.facet(facetDoc.view());

    PaginatedVideos pageResult;
    pageResult.page = query.page;
    pageResult.limit = query.limit;
    pageResult.total = 0;
    pageResult.total_pages = 0;
    if (query.limit > 0) {
        pageResult.videos.reserve(static_cast<size_t>(query.limit)); // Evita realocaciones dinámicas
    }

    auto cursor = col.aggregate(pipe);
    for (auto&& doc : cursor) {
        if (doc["metadata"] && doc["metadata"].type() == bsoncxx::type::k_array) {
            auto metaArr = doc["metadata"].get_array().value;
            if (!metaArr.empty()) {
                auto firstMeta = (*metaArr.begin()).get_document().value;
                if (firstMeta["total"]) {
                    if (firstMeta["total"].type() == bsoncxx::type::k_int64) {
                        pageResult.total = firstMeta["total"].get_int64().value;
                    } else if (firstMeta["total"].type() == bsoncxx::type::k_int32) {
                        pageResult.total = static_cast<long long>(firstMeta["total"].get_int32().value);
                    }
                }
            }
        }

        if (doc["data"] && doc["data"].type() == bsoncxx::type::k_array) {
            for (const auto& item : doc["data"].get_array().value) {
                if (item.type() == bsoncxx::type::k_document) {
                    pageResult.videos.push_back(documentToVideo(item.get_document().value));
                }
            }
        }
    }

    pageResult.total_pages = (query.limit > 0)
        ? (pageResult.total + query.limit - 1) / query.limit
        : 0;
    return pageResult;
}

std::optional<Video> MongoVideoRepository::findById(const std::string& id) {
    auto client = pool_.acquire();
    auto col = (*client)[dbName_][collectionName_];

    auto maybeDoc = col.find_one(document{} << "_id" << bsoncxx::oid(id) << finalize);
    if (!maybeDoc) return std::nullopt;
    return documentToVideo(maybeDoc->view());
}

std::string MongoVideoRepository::insert(const CreateVideoInput& input) {
    auto client = pool_.acquire();
    auto col = (*client)[dbName_][collectionName_];

    bsoncxx::builder::stream::array tagsBuilder;
    for (const auto& tag : input.etiquetas) {
        tagsBuilder << tag;
    }

    auto now = bsoncxx::types::b_date{std::chrono::system_clock::now()};
    auto docBuilder = document{};
    docBuilder << "titulo" << input.titulo
           << "autor" << input.autor
           << "duracion" << static_cast<std::int64_t>(input.duracion)
           << "fecha_carga" << now
           << "tema" << input.tema
           << "etiquetas" << tagsBuilder
           << "estado_acceso" << input.estado_acceso;

    if (input.url_stream.has_value() && !input.url_stream->empty()) {
        docBuilder << "url_stream" << *input.url_stream;
    }

    auto result = col.insert_one(docBuilder << finalize);
    if (!result) {
        throw std::runtime_error("Failed to insert metadata");
    }
    return result->inserted_id().get_oid().value.to_string();
}

bool MongoVideoRepository::update(const std::string& id, const UpdateVideoInput& input) {
    auto client = pool_.acquire();
    auto col = (*client)[dbName_][collectionName_];

    bsoncxx::builder::stream::document setFields;
    if (input.titulo.has_value()) setFields << "titulo" << *input.titulo;
    if (input.tema.has_value()) setFields << "tema" << *input.tema;
    if (input.estado_acceso.has_value()) setFields << "estado_acceso" << *input.estado_acceso;
    if (input.url_stream.has_value()) setFields << "url_stream" << *input.url_stream;

    if (input.etiquetas.has_value()) {
        bsoncxx::builder::stream::array tagsBuilder;
        for (const auto& tag : *input.etiquetas) {
            tagsBuilder << tag;
        }
        setFields << "etiquetas" << tagsBuilder;
    }

    auto updateDoc = document{} << "$set" << (setFields << finalize) << finalize;
    auto result = col.update_one(document{} << "_id" << bsoncxx::oid(id) << finalize, updateDoc.view());
    return result && result->matched_count() > 0;
}

bool MongoVideoRepository::remove(const std::string& id) {
    auto client = pool_.acquire();
    auto col = (*client)[dbName_][collectionName_];

    auto result = col.delete_one(document{} << "_id" << bsoncxx::oid(id) << finalize);
    return result && result->deleted_count() > 0;
}