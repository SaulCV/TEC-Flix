#include "crow.h"
#include "crow/middlewares/cors.h"
#ifdef DELETE
#undef DELETE
#endif

#include <bsoncxx/builder/stream/array.hpp>
#include <bsoncxx/builder/stream/document.hpp>
#include <bsoncxx/builder/stream/helpers.hpp>
#include <bsoncxx/exception/exception.hpp>
#include <bsoncxx/json.hpp>
#include <bsoncxx/oid.hpp>
#include <bsoncxx/types.hpp>

#include <mongocxx/client.hpp>
#include <mongocxx/exception/exception.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/options/find.hpp>
#include <mongocxx/pool.hpp>
#include <mongocxx/uri.hpp>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

using bsoncxx::builder::stream::close_array;
using bsoncxx::builder::stream::close_document;
using bsoncxx::builder::stream::document;
using bsoncxx::builder::stream::finalize;
using bsoncxx::builder::stream::open_array;
using bsoncxx::builder::stream::open_document;

// Convierte un documento BSON de MongoDB a JSON plano para el Frontend
crow::json::wvalue bsonToCrowJson(bsoncxx::document::view doc) {
    crow::json::wvalue res;

    if (doc["_id"] && doc["_id"].type() == bsoncxx::type::k_oid) {
        res["id"] = doc["_id"].get_oid().value.to_string();
    }
    if (doc["titulo"] && doc["titulo"].type() == bsoncxx::type::k_string) {
        res["titulo"] = std::string(doc["titulo"].get_string().value);
    }
    if (doc["autor"] && doc["autor"].type() == bsoncxx::type::k_string) {
        res["autor"] = std::string(doc["autor"].get_string().value);
    }
    if (doc["tema"] && doc["tema"].type() == bsoncxx::type::k_string) {
        res["tema"] = std::string(doc["tema"].get_string().value);
    }
    if (doc["estado_acceso"] && doc["estado_acceso"].type() == bsoncxx::type::k_string) {
        res["estado_acceso"] = std::string(doc["estado_acceso"].get_string().value);
    }
    if (doc["url_stream"] && doc["url_stream"].type() == bsoncxx::type::k_string) {
        res["url_stream"] = std::string(doc["url_stream"].get_string().value);
    }

    // Duración (soporta int32, int64 o double)
    if (doc["duracion"]) {
        if (doc["duracion"].type() == bsoncxx::type::k_int32) {
            res["duracion"] = doc["duracion"].get_int32().value;
        } else if (doc["duracion"].type() == bsoncxx::type::k_int64) {
            res["duracion"] = doc["duracion"].get_int64().value;
        } else if (doc["duracion"].type() == bsoncxx::type::k_double) {
            res["duracion"] = doc["duracion"].get_double().value;
        }
    }

    // Fecha de carga (soporta BSON Date o String ISO)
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
            res["fecha_carga"] = oss.str();
        } else if (doc["fecha_carga"].type() == bsoncxx::type::k_string) {
            res["fecha_carga"] = std::string(doc["fecha_carga"].get_string().value);
        }
    }

    // Arreglo de etiquetas
    crow::json::wvalue::list tagsList;
    if (doc["etiquetas"] && doc["etiquetas"].type() == bsoncxx::type::k_array) {
        for (const auto& elem : doc["etiquetas"].get_array().value) {
            if (elem.type() == bsoncxx::type::k_string) {
                tagsList.push_back(std::string(elem.get_string().value));
            }
        }
    }
    res["etiquetas"] = std::move(tagsList);

    return res;
}

int main() {
    // Inicializar driver de MongoDB (una sola vez en todo el proceso)
    mongocxx::instance mongoInstance{};
    mongocxx::pool mongoPool{mongocxx::uri{"mongodb://localhost:27017"}};

    const std::string DB_NAME = "canal_videos";
    const std::string COLLECTION_NAME = "videos";

    // Crear índices para optimizar consultas pesadas de filtrado y ordenamiento
    try {
        auto client = mongoPool.acquire();
        auto col = (*client)[DB_NAME][COLLECTION_NAME];
        col.create_index(document{} << "estado_acceso" << 1 << "autor" << 1 << finalize);
        col.create_index(document{} << "titulo" << 1 << finalize);
        col.create_index(document{} << "autor" << 1 << finalize);
        col.create_index(document{} << "fecha_carga" << -1 << finalize);
    } catch (const std::exception& e) {
        std::cerr << "[WARN] No se pudieron crear indices iniciales: " << e.what() << std::endl;
    }

    crow::App<crow::CORSHandler> app;
    auto& cors = app.get_middleware<crow::CORSHandler>();
    cors.global()
        .origin("*")
        .methods("GET"_method, "POST"_method, "PUT"_method, "PATCH"_method, "DELETE"_method, "OPTIONS"_method)
        .headers("Content-Type", "Authorization");

    // 1. Health Check (Dashboard V1.0 y Balanceador V2.0)
    CROW_ROUTE(app, "/health").methods("GET"_method)
    ([&mongoPool]() {
        try {
            auto client = mongoPool.acquire();
            (*client)["admin"].run_command(document{} << "ping" << 1 << finalize);
            crow::json::wvalue res;
            res["status"] = "healthy";
            res["service"] = "metadata-api";
            return crow::response(200, res);
        } catch (const std::exception& e) {
            crow::json::wvalue res;
            res["status"] = "unhealthy";
            res["error"] = e.what();
            return crow::response(503, res);
        }
    });

    // 2. Consultar Catálogo Paginado y Ordenado
    // GET /videos?user=kevin_tec&page=1&limit=10&sortBy=fecha_carga&order=desc
    CROW_ROUTE(app, "/videos").methods("GET"_method)
    ([&mongoPool, &DB_NAME, &COLLECTION_NAME](const crow::request& req) {
        const char* userParam = req.url_params.get("user");
        const char* pageParam = req.url_params.get("page");
        const char* limitParam = req.url_params.get("limit");
        const char* sortByParam = req.url_params.get("sortBy");
        const char* orderParam = req.url_params.get("order");

        std::string currentUser = userParam ? std::string(userParam) : "";

        int page = 1;
        int limit = 10;
        try {
            if (pageParam) page = std::max(1, std::stoi(pageParam));
            if (limitParam) limit = std::clamp(std::stoi(limitParam), 1, 100);
        } catch (...) {
            return crow::response(400, R"({"error": "Invalid page or limit parameter"})");
        }

        // Lista blanca de campos ordenables permitidos por el requerimiento
        std::string sortBy = sortByParam ? std::string(sortByParam) : "fecha_carga";
        if (sortBy != "titulo" && sortBy != "autor" && sortBy != "fecha_carga") {
            return crow::response(400, R"({"error": "sortBy must be titulo, autor, or fecha_carga"})");
        }

        int sortDir = -1; // Descendente por defecto
        if (orderParam) {
            std::string ord(orderParam);
            if (ord == "asc" || ord == "1") sortDir = 1;
            else if (ord == "desc" || ord == "-1") sortDir = -1;
            else return crow::response(400, R"({"error": "order must be asc or desc"})");
        }

        try {
            auto client = mongoPool.acquire();
            auto col = (*client)[DB_NAME][COLLECTION_NAME];

            // Filtro: Videos públicos O videos propios del usuario
            bsoncxx::document::value filter = currentUser.empty()
                ? (document{} << "estado_acceso" << "público" << finalize)
                : (document{} << "$or" << open_array
                              << open_document << "estado_acceso" << "publico" << close_document
                              << open_document << "autor" << currentUser << close_document
                              << close_array << finalize);

            long long totalDocs = col.count_documents(filter.view());
            long long skip = static_cast<long long>(page - 1) * limit;

            mongocxx::options::find opts;
            opts.sort(document{} << sortBy << sortDir << finalize);
            opts.skip(skip);
            opts.limit(limit);

            auto cursor = col.find(filter.view(), opts);

            crow::json::wvalue::list videosList;
            for (auto&& doc : cursor) {
                videosList.push_back(bsonToCrowJson(doc));
            }

            long long totalPages = (totalDocs + limit - 1) / limit;

            crow::json::wvalue res;
            res["page"] = page;
            res["limit"] = limit;
            res["total"] = totalDocs;
            res["total_pages"] = totalPages;
            res["videos"] = std::move(videosList);
            return crow::response(200, res);

        } catch (const mongocxx::exception& e) {
            crow::json::wvalue err;
            err["error"] = e.what();
            return crow::response(500, err);
        }
    });

    // 3. Consultar Metadata de un Video Específico
    CROW_ROUTE(app, "/videos/<string>").methods("GET"_method)
    ([&mongoPool, &DB_NAME, &COLLECTION_NAME](std::string videoId) {
        bsoncxx::oid oid;
        try {
            oid = bsoncxx::oid(videoId);
        } catch (const bsoncxx::exception&) {
            return crow::response(400, R"({"error": "Invalid video ID format"})");
        }

        try {
            auto client = mongoPool.acquire();
            auto col = (*client)[DB_NAME][COLLECTION_NAME];

            auto maybeDoc = col.find_one(document{} << "_id" << oid << finalize);
            if (!maybeDoc) {
                return crow::response(404, R"({"error": "Video not found"})");
            }

            return crow::response(200, bsonToCrowJson(maybeDoc->view()));
        } catch (const mongocxx::exception& e) {
            crow::json::wvalue err;
            err["error"] = e.what();
            return crow::response(500, err);
        }
    });

    // 4. Registrar Metadata de un Nuevo Video
    CROW_ROUTE(app, "/videos").methods("POST"_method)
    ([&mongoPool, &DB_NAME, &COLLECTION_NAME](const crow::request& req) {
        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object ||
            !body.has("titulo") || body["titulo"].t() != crow::json::type::String ||
            !body.has("autor") || body["autor"].t() != crow::json::type::String ||
            !body.has("duracion") || body["duracion"].t() != crow::json::type::Number ||
            !body.has("tema") || body["tema"].t() != crow::json::type::String ||
            !body.has("estado_acceso") || body["estado_acceso"].t() != crow::json::type::String) {
            return crow::response(400, R"({"error": "Missing or invalid required fields"})");
        }

        std::string titulo = body["titulo"].s();
        std::string autor = body["autor"].s();
        int duracion = static_cast<int>(body["duracion"].i());
        std::string tema = body["tema"].s();
        std::string estado = body["estado_acceso"].s();

        if (titulo.empty() || autor.empty() || tema.empty() || duracion <= 0) {
            return crow::response(400, R"({"error": "Fields cannot be empty and duracion must be > 0"})");
        }
        if (estado != "público" && estado != "privado") {
            return crow::response(400, R"({"error": "estado_acceso must be publico or privado"})");
        }

        bsoncxx::builder::stream::array tagsBuilder;
        if (body.has("etiquetas")) {
            if (body["etiquetas"].t() != crow::json::type::List) {
                return crow::response(400, R"({"error": "etiquetas must be an array of strings"})");
            }
            for (const auto& tag : body["etiquetas"]) {
                if (tag.t() != crow::json::type::String) {
                    return crow::response(400, R"({"error": "All etiquetas must be strings"})");
                }
                tagsBuilder << std::string(tag.s());
            }
        }

        try {
            auto client = mongoPool.acquire();
            auto col = (*client)[DB_NAME][COLLECTION_NAME];

            auto now = bsoncxx::types::b_date{std::chrono::system_clock::now()};
            auto docBuilder = document{};
            docBuilder << "titulo" << titulo
                       << "autor" << autor
                       << "duracion" << duracion
                       << "fecha_carga" << now
                       << "tema" << tema
                       << "etiquetas" << tagsBuilder
                       << "estado_acceso" << estado;

            if (body.has("url_stream") && body["url_stream"].t() == crow::json::type::String) {
                docBuilder << "url_stream" << std::string(body["url_stream"].s());
            }

            auto result = col.insert_one(docBuilder << finalize);
            if (!result) {
                return crow::response(500, R"({"error": "Failed to insert metadata"})");
            }

            crow::json::wvalue res;
            res["status"] = "success";
            res["id"] = result->inserted_id().get_oid().value.to_string();
            return crow::response(201, res);

        } catch (const mongocxx::exception& e) {
            // Si el $jsonSchema de MongoDB rechaza el documento, devuelve el detalle
            crow::json::wvalue err;
            err["error"] = e.what();
            return crow::response(400, err);
        }
    });

    // 5. Editar Metadata de un Video (título, tema, etiquetas, estado_acceso)
    CROW_ROUTE(app, "/videos/<string>").methods("PUT"_method, "PATCH"_method)
    ([&mongoPool, &DB_NAME, &COLLECTION_NAME](const crow::request& req, std::string videoId) {
        bsoncxx::oid oid;
        try {
            oid = bsoncxx::oid(videoId);
        } catch (const bsoncxx::exception&) {
            return crow::response(400, R"({"error": "Invalid video ID format"})");
        }

        auto body = crow::json::load(req.body);
        if (!body || body.t() != crow::json::type::Object) {
            return crow::response(400, R"({"error": "Invalid JSON"})");
        }

        bsoncxx::builder::stream::document setFields;
        bool hasUpdates = false;

        if (body.has("titulo")) {
            if (body["titulo"].t() != crow::json::type::String || std::string(body["titulo"].s()).empty()) {
                return crow::response(400, R"({"error": "Invalid titulo"})");
            }
            setFields << "titulo" << std::string(body["titulo"].s());
            hasUpdates = true;
        }
        if (body.has("tema")) {
            if (body["tema"].t() != crow::json::type::String || std::string(body["tema"].s()).empty()) {
                return crow::response(400, R"({"error": "Invalid tema"})");
            }
            setFields << "tema" << std::string(body["tema"].s());
            hasUpdates = true;
        }
        if (body.has("estado_acceso")) {
            if (body["estado_acceso"].t() != crow::json::type::String) {
                return crow::response(400, R"({"error": "Invalid estado_acceso"})");
            }
            std::string estado = body["estado_acceso"].s();
            if (estado != "publico" && estado != "privado") {
                return crow::response(400, R"({"error": "estado_acceso must be publico or privado"})");
            }
            setFields << "estado_acceso" << estado;
            hasUpdates = true;
        }
        if (body.has("etiquetas")) {
            if (body["etiquetas"].t() != crow::json::type::List) {
                return crow::response(400, R"({"error": "etiquetas must be an array"})");
            }
            bsoncxx::builder::stream::array tagsBuilder;
            for (const auto& tag : body["etiquetas"]) {
                if (tag.t() != crow::json::type::String) {
                    return crow::response(400, R"({"error": "All etiquetas must be strings"})");
                }
                tagsBuilder << std::string(tag.s());
            }
            setFields << "etiquetas" << tagsBuilder;
            hasUpdates = true;
        }

        if (!hasUpdates) {
            return crow::response(400, R"({"error": "No valid updatable fields provided"})");
        }

        try {
            auto client = mongoPool.acquire();
            auto col = (*client)[DB_NAME][COLLECTION_NAME];

            auto updateDoc = document{} << "$set" << (setFields << finalize) << finalize;
            auto result = col.update_one(document{} << "_id" << oid << finalize, updateDoc.view());

            if (!result || result->matched_count() == 0) {
                return crow::response(404, R"({"error": "Video not found"})");
            }

            crow::json::wvalue res;
            res["status"] = "success";
            res["message"] = "Metadata updated";
            return crow::response(200, res);

        } catch (const mongocxx::exception& e) {
            crow::json::wvalue err;
            err["error"] = e.what();
            return crow::response(400, err);
        }
    });

    // 6. Eliminar Metadata de un Video
    CROW_ROUTE(app, "/videos/<string>").methods("DELETE"_method)
    ([&mongoPool, &DB_NAME, &COLLECTION_NAME](std::string videoId) {
        bsoncxx::oid oid;
        try {
            oid = bsoncxx::oid(videoId);
        } catch (const bsoncxx::exception&) {
            return crow::response(400, R"({"error": "Invalid video ID format"})");
        }

        try {
            auto client = mongoPool.acquire();
            auto col = (*client)[DB_NAME][COLLECTION_NAME];

            auto result = col.delete_one(document{} << "_id" << oid << finalize);
            if (!result || result->deleted_count() == 0) {
                return crow::response(404, R"({"error": "Video not found"})");
            }

            crow::json::wvalue res;
            res["status"] = "success";
            res["message"] = "Metadata deleted";
            return crow::response(200, res);

        } catch (const mongocxx::exception& e) {
            crow::json::wvalue err;
            err["error"] = e.what();
            return crow::response(500, err);
        }
    });

    app.port(18081).multithreaded().run();
}