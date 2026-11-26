#include <gtest/gtest.h>
#include <mongocxx/client.hpp>
#include <mongocxx/instance.hpp>
#include <mongocxx/pool.hpp>
#include <mongocxx/uri.hpp>

#include <algorithm>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "controller/MetadataController.hpp"
#include "repository/IVideoRepository.hpp"
#include "repository/MongoVideoRepository.hpp"
#include "service/MetadataService.hpp"
#include "utils/VideoValidator.hpp"
#ifdef DELETE
#undef DELETE
#endif

// Repositorio en memoria para aislar MetadataService de MongoDB
class FakeVideoRepository : public IVideoRepository {
public:
    std::unordered_map<std::string, Video> store;
    bool healthy = true;
    bool throwOnOp = false;
    int nextId = 1;

    bool ping() override {
        if (!healthy) throw std::runtime_error("MongoDB unreachable");
        return true;
    }

    PaginatedVideos findCatalog(const CatalogQuery& query) override {
        if (throwOnOp) throw std::runtime_error("DB query failed");

        std::vector<Video> filtered;
        for (const auto& [id, v] : store) {
            if (v.estado_acceso == "público" || (!query.user.empty() && v.autor == query.user)) {
                filtered.push_back(v);
            }
        }

        PaginatedVideos res;
        res.page = query.page;
        res.limit = query.limit;
        res.total = static_cast<long long>(filtered.size());
        res.total_pages = (res.total + query.limit - 1) / query.limit;

        size_t start = static_cast<size_t>((query.page - 1) * query.limit);
        for (size_t i = start; i < filtered.size() && res.videos.size() < static_cast<size_t>(query.limit); ++i) {
            res.videos.push_back(filtered[i]);
        }
        return res;
    }

    std::optional<Video> findById(const std::string& id) override {
        if (throwOnOp) throw std::runtime_error("DB find failed");
        auto it = store.find(id);
        if (it == store.end()) return std::nullopt;
        return it->second;
    }

    std::string insert(const CreateVideoInput& input) override {
        if (throwOnOp) throw std::runtime_error("DB insert failed");
        char buf[25];
        std::snprintf(buf, sizeof(buf), "%024d", nextId++);
        std::string id(buf);

        Video v;
        v.id = id;
        v.titulo = input.titulo;
        v.autor = input.autor;
        v.duracion = input.duracion;
        v.fecha_carga = "2026-11-25T12:00:00Z";
        v.tema = input.tema;
        v.etiquetas = input.etiquetas;
        v.estado_acceso = input.estado_acceso;
        v.url_stream = input.url_stream;
        store[id] = v;
        return id;
    }

    bool update(const std::string& id, const UpdateVideoInput& input) override {
        if (throwOnOp) throw std::runtime_error("DB update failed");
        auto it = store.find(id);
        if (it == store.end()) return false;

        if (input.titulo.has_value()) it->second.titulo = *input.titulo;
        if (input.tema.has_value()) it->second.tema = *input.tema;
        if (input.estado_acceso.has_value()) it->second.estado_acceso = *input.estado_acceso;
        if (input.etiquetas.has_value()) it->second.etiquetas = *input.etiquetas;
        if (input.url_stream.has_value()) it->second.url_stream = *input.url_stream;
        return true;
    }

    bool remove(const std::string& id) override {
        if (throwOnOp) throw std::runtime_error("DB delete failed");
        return store.erase(id) > 0;
    }
};

// ============================================================================
// 1. Pruebas de Validadores (VideoValidator)
// ============================================================================
TEST(VideoValidatorTest, ValidatesObjectIdsAndSortParams) {
    EXPECT_TRUE(VideoValidator::isValidObjectId("6561f1a2b3c4d5e6f7a8b9c0"));
    EXPECT_FALSE(VideoValidator::isValidObjectId("1234"));
    EXPECT_FALSE(VideoValidator::isValidObjectId("6561f1a2b3c4d5e6f7a8b9zz"));

    EXPECT_TRUE(VideoValidator::isValidSortField("titulo"));
    EXPECT_TRUE(VideoValidator::isValidSortField("autor"));
    EXPECT_TRUE(VideoValidator::isValidSortField("fecha_carga"));
    EXPECT_FALSE(VideoValidator::isValidSortField("duracion"));

    EXPECT_EQ(VideoValidator::parseSortDirection("asc"), 1);
    EXPECT_EQ(VideoValidator::parseSortDirection("1"), 1);
    EXPECT_EQ(VideoValidator::parseSortDirection("desc"), -1);
    EXPECT_EQ(VideoValidator::parseSortDirection("-1"), -1);
    EXPECT_FALSE(VideoValidator::parseSortDirection("random").has_value());
}

TEST(VideoValidatorTest, NormalizesAccessStateAndValidatesInputs) {
    EXPECT_EQ(VideoValidator::normalizeAccessState("publico"), "público");
    EXPECT_EQ(VideoValidator::normalizeAccessState("público"), "público");
    EXPECT_EQ(VideoValidator::normalizeAccessState("privado"), "privado");
    EXPECT_FALSE(VideoValidator::normalizeAccessState("oculto").has_value());

    CreateVideoInput createIn{"Intro C++", "Kevin", 300, "Backend", {"cpp"}, "publico", std::nullopt};
    EXPECT_FALSE(VideoValidator::validateCreateInput(createIn).has_value());
    EXPECT_EQ(createIn.estado_acceso, "público");

    CreateVideoInput badCreate{"", "Kevin", 0, "Backend", {}, "publico", std::nullopt};
    EXPECT_TRUE(VideoValidator::validateCreateInput(badCreate).has_value());

    CreateVideoInput badState{"Intro", "Kevin", 100, "Backend", {}, "invalido", std::nullopt};
    EXPECT_TRUE(VideoValidator::validateCreateInput(badState).has_value());

    UpdateVideoInput emptyUpd;
    EXPECT_TRUE(VideoValidator::validateUpdateInput(emptyUpd).has_value());

    UpdateVideoInput badTitleUpd;
    badTitleUpd.titulo = "";
    EXPECT_TRUE(VideoValidator::validateUpdateInput(badTitleUpd).has_value());

    UpdateVideoInput badTemaUpd;
    badTemaUpd.tema = "";
    EXPECT_TRUE(VideoValidator::validateUpdateInput(badTemaUpd).has_value());

    UpdateVideoInput badUrlUpd;
    badUrlUpd.url_stream = "";
    EXPECT_TRUE(VideoValidator::validateUpdateInput(badUrlUpd).has_value());

    UpdateVideoInput badEstadoUpd;
    badEstadoUpd.estado_acceso = "otro";
    EXPECT_TRUE(VideoValidator::validateUpdateInput(badEstadoUpd).has_value());

    UpdateVideoInput validUpd;
    validUpd.titulo = "Nuevo Titulo";
    validUpd.tema = "Sistemas";
    validUpd.estado_acceso = "publico";
    validUpd.etiquetas = std::vector<std::string>{"tag1"};
    validUpd.url_stream = "http://localhost:18082/stream/1/manifest.mpd";
    EXPECT_FALSE(VideoValidator::validateUpdateInput(validUpd).has_value());
    EXPECT_EQ(validUpd.estado_acceso, "público");
}

// ============================================================================
// 2. Pruebas de Lógica de Negocio (MetadataService)
// ============================================================================
TEST(MetadataServiceTest, HealthAndCrudLifecycle) {
    FakeVideoRepository repo;
    MetadataService service(repo);

    EXPECT_TRUE(service.checkHealth().ok());
    repo.healthy = false;
    EXPECT_EQ(service.checkHealth().status_code, 503);
    repo.healthy = true;

    // Crear público y privado
    auto c1 = service.createVideo({"Video Publico", "Kevin", 120, "Redes", {"net"}, "publico", "http://stream/1.mpd"});
    ASSERT_TRUE(c1.ok());
    EXPECT_EQ(c1.status_code, 201);

    auto c2 = service.createVideo({"Video Privado", "Saul", 240, "DB", {"mongo"}, "privado", std::nullopt});
    ASSERT_TRUE(c2.ok());

    // Catálogo anónimo solo ve público; Saul ve ambos
    auto anonCat = service.getCatalog("", 1, 10, "fecha_carga", "desc");
    ASSERT_TRUE(anonCat.ok());
    EXPECT_EQ(anonCat.data->total, 1);

    auto saulCat = service.getCatalog("Saul", 1, 10, "titulo", "asc");
    ASSERT_TRUE(saulCat.ok());
    EXPECT_EQ(saulCat.data->total, 2);

    // Parámetros inválidos de catálogo
    EXPECT_EQ(service.getCatalog("", 1, 10, "invalido", "desc").status_code, 400);
    EXPECT_EQ(service.getCatalog("", 1, 10, "titulo", "invalido").status_code, 400);

    // Obtener por ID
    EXPECT_EQ(service.getVideoById("bad-id").status_code, 400);
    EXPECT_EQ(service.getVideoById("000000000000000000000999").status_code, 404);
    auto fetched = service.getVideoById(*c1.data);
    ASSERT_TRUE(fetched.ok());
    EXPECT_EQ(fetched.data->titulo, "Video Publico");

    // Actualizar
    UpdateVideoInput upd;
    upd.titulo = "Video Editado";
    EXPECT_EQ(service.updateVideo("bad-id", upd).status_code, 400);
    EXPECT_EQ(service.updateVideo("000000000000000000000999", upd).status_code, 404);
    EXPECT_TRUE(service.updateVideo(*c1.data, upd).ok());

    // Eliminar
    EXPECT_EQ(service.deleteVideo("bad-id").status_code, 400);
    EXPECT_EQ(service.deleteVideo("000000000000000000000999").status_code, 404);
    EXPECT_TRUE(service.deleteVideo(*c1.data).ok());

    // Simular excepciones internas del repositorio
    repo.throwOnOp = true;
    EXPECT_EQ(service.getCatalog("", 1, 10, "titulo", "asc").status_code, 500);
    EXPECT_EQ(service.getVideoById(*c2.data).status_code, 500);
    EXPECT_EQ(service.createVideo({"T", "A", 10, "S", {}, "publico", std::nullopt}).status_code, 400);
    EXPECT_EQ(service.updateVideo(*c2.data, upd).status_code, 400);
    EXPECT_EQ(service.deleteVideo(*c2.data).status_code, 500);
}

// ============================================================================
// 3. Pruebas de Rutas HTTP (MetadataController sin sockets)
// ============================================================================
class MetadataControllerTest : public ::testing::Test {
protected:
    FakeVideoRepository repo;
    MetadataService service{repo};
    MetadataController controller{service};
    MetadataApp app;

    void SetUp() override {
        auto meter = opentelemetry::metrics::Provider::GetMeterProvider()->GetMeter("metadata-test");
        app.get_middleware<HttpMetricsMiddleware>().init(meter);
        controller.registerRoutes(app);
        app.validate();
    }

    crow::response sendRequest(crow::HTTPMethod method, const std::string& fullUrl, const std::string& body = "") {
        crow::request req;
        crow::response res;
        req.method = method;

        auto qPos = fullUrl.find('?');
        if (qPos != std::string::npos) {
            req.url = fullUrl.substr(0, qPos);
            req.url_params = crow::query_string(fullUrl.substr(qPos));
        } else {
            req.url = fullUrl;
        }

        req.body = body;
        app.handle_full(req, res);
        return res;
    }
};

TEST_F(MetadataControllerTest, FullHttpLifecycleAndValidationErrors) {
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/health").code, 200);
    repo.healthy = false;
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/health").code, 503);
    repo.healthy = true;

    // POST errores de payload
    EXPECT_EQ(sendRequest(crow::HTTPMethod::POST, "/videos", "{bad").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::POST, "/videos",
        R"({"titulo":"T","autor":"A","duracion":10,"tema":"S","estado_acceso":"publico","etiquetas":"no-array"})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::POST, "/videos",
        R"({"titulo":"T","autor":"A","duracion":10,"tema":"S","estado_acceso":"publico","etiquetas":[123]})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::POST, "/videos",
        R"({"titulo":"T","autor":"A","duracion":10,"tema":"S","estado_acceso":"publico","url_stream":123})").code, 400);

    // POST válido
    auto created = sendRequest(crow::HTTPMethod::POST, "/videos",
        R"({"titulo":"Arquitectura C++","autor":"Kevin","duracion":600,"tema":"Software","etiquetas":["cpp","crow"],"estado_acceso":"público","url_stream":"http://localhost:18082/stream/1/manifest.mpd"})");
    EXPECT_EQ(created.code, 201);

    auto bodyJson = crow::json::load(created.body);
    std::string id = bodyJson["id"].s();

    // GET catálogo y por ID
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/videos?user=Kevin&page=1&limit=5&sortBy=titulo&order=asc").code, 200);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/videos?page=abc").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/videos?sortBy=invalido").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/videos/" + id).code, 200);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::GET, "/videos/id-invalido").code, 400);

    // PATCH/PUT validaciones y actualización exitosa
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, "{bad").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"titulo":123})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"tema":123})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"estado_acceso":123})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"url_stream":123})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"etiquetas":"no"})").code, 400);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id, R"({"etiquetas":[99]})").code, 400);

    auto updated = sendRequest(crow::HTTPMethod::PATCH, "/videos/" + id,
        R"({"titulo":"Editado","tema":"Redes","estado_acceso":"privado","etiquetas":["tag"],"url_stream":"http://stream/2.mpd"})");
    EXPECT_EQ(updated.code, 200);

    // DELETE
    EXPECT_EQ(sendRequest(crow::HTTPMethod::DELETE, "/videos/" + id).code, 200);
    EXPECT_EQ(sendRequest(crow::HTTPMethod::DELETE, "/videos/" + id).code, 404);
}

// ============================================================================
// 4. Prueba de Integración MongoVideoRepository (se ejecuta si MongoDB está activo)
// ============================================================================
TEST(MongoVideoRepositoryTest, CrudAgainstMongoIfAvailable) {
    static mongocxx::instance mongoInstance{};
    const char* envUri = std::getenv("MONGODB_URI");
    std::string uriStr = envUri ? envUri : "mongodb://localhost:27017";

    mongocxx::pool pool{mongocxx::uri{uriStr}};
    MongoVideoRepository repo(pool, "canal_videos_test", "videos_test");

    try {
        repo.ping();
    } catch (...) {
        GTEST_SKIP() << "MongoDB no esta activo localmente; se omiten pruebas de MongoVideoRepository.";
    }

    {
        auto client = pool.acquire();
        (*client)["canal_videos_test"]["videos_test"].drop();
    }

    repo.ensureIndexes();

    CreateVideoInput in{"Test Mongo", "Kevin", 180, "Datos II", {"bson"}, "público", "http://stream/test.mpd"};
    std::string insertedId = repo.insert(in);
    EXPECT_EQ(insertedId.size(), 24u);

    auto found = repo.findById(insertedId);
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(found->titulo, "Test Mongo");

    auto cat = repo.findCatalog(CatalogQuery{"Kevin", 1, 10, "fecha_carga", -1});
    EXPECT_EQ(cat.total, 1);

    UpdateVideoInput upd;
    upd.titulo = "Test Mongo Actualizado";
    upd.tema = "NoSQL";
    upd.estado_acceso = "privado";
    upd.etiquetas = std::vector<std::string>{"bson", "test"};
    upd.url_stream = "http://stream/updated.mpd";
    EXPECT_TRUE(repo.update(insertedId, upd));

    EXPECT_TRUE(repo.remove(insertedId));
    EXPECT_FALSE(repo.findById(insertedId).has_value());

}
#ifdef ENABLE_COVERAGE
#ifdef _WIN32
#include <windows.h>
#ifdef DELETE
#undef DELETE
#endif
#else
extern "C" void __gcov_dump(void);
#endif

class CoverageFlushEnvironment : public ::testing::Environment {
public:
    void TearDown() override {
#ifdef _WIN32
        using GcovDumpFn = void (*)();
        auto fn = reinterpret_cast<GcovDumpFn>(
            GetProcAddress(GetModuleHandleA(nullptr), "__gcov_dump"));
        if (fn) fn();
#else
        __gcov_dump();
#endif
    }
};

static ::testing::Environment* const covEnv =
    ::testing::AddGlobalTestEnvironment(new CoverageFlushEnvironment());
#endif

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    int result = RUN_ALL_TESTS();
    std::fflush(nullptr);
#ifdef _WIN32
    std::_Exit(result);
#else
    return result;
#endif
}