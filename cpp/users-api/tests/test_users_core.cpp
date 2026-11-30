#include <gtest/gtest.h>
#include <opentelemetry/metrics/provider.h>

#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

#include "api/UserController.hpp"
#include "service/UserService.hpp"
#include "storage/BTreeUserRepository.hpp"
#include "storage/IUserRepository.hpp"
#include "utils/SHA256.hpp"
#include "utils/UserValidator.hpp"
#include "api/ReplicationController.hpp"
#include "config/ServerConfig.hpp"
#include "replication/ReplicatingUserRepository.hpp"
#include "replication/ReplicationClient.hpp"
#include "replication/UserCodec.hpp"
#include "storage/SynchronizedUserRepository.hpp"

namespace fs = std::filesystem;

// Repositorio en memoria para aislar UserService del disco
class FakeUserRepository : public IUserRepository {
public:
    std::unordered_map<std::string, User> store;

    std::optional<User> findByUsername(const std::string& username) override {
        auto it = store.find(username);
        if (it == store.end()) return std::nullopt;
        return it->second;
    }

    void insert(const User& user) override {
        store[std::string(user.username)] = user;
    }

    bool update(const User& user) override {
        auto it = store.find(std::string(user.username));
        if (it == store.end()) return false;
        it->second = user;
        return true;
    }
};

// ============================================================================
// 1. Pruebas de Validadores y SHA-256
// ============================================================================
TEST(ValidatorAndCryptoTest, SHA256ProducesDeterministic64CharHex) {
    std::string h1 = SHA256::hashPassword("kevin", "secret123");
    std::string h2 = SHA256::hashPassword("kevin", "secret123");
    std::string h3 = SHA256::hashPassword("otro", "secret123");

    EXPECT_EQ(h1.size(), 64u);
    EXPECT_EQ(h1, h2);
    EXPECT_NE(h1, h3);
}

TEST(ValidatorAndCryptoTest, ValidatesUsernameAndPasswordRules) {
    EXPECT_TRUE(UserValidator::isValidUsername("kevin_dev"));
    EXPECT_FALSE(UserValidator::isValidUsername(""));
    EXPECT_FALSE(UserValidator::isValidUsername("kevin abarca"));
    EXPECT_FALSE(UserValidator::isValidUsername("kevin/admin"));
    EXPECT_FALSE(UserValidator::isValidUsername(std::string(50, 'a')));

    EXPECT_TRUE(UserValidator::isValidPassword("123456"));
    EXPECT_FALSE(UserValidator::isValidPassword(""));
    EXPECT_FALSE(UserValidator::isValidPassword(std::string(129, 'x')));
}

// ============================================================================
// 2. Pruebas de Persistencia en Disco (BTree<User, 5> y BTreeUserRepository)
// ============================================================================
TEST(BTreeRepositoryTest, InsertSplitsNodesUpdateAndPersistsAcrossReopen) {
    fs::path tempFile = fs::temp_directory_path() / "tecflix_test_users.bin";
    fs::remove(tempFile);

    {
        BTreeUserRepository repo(tempFile.string());
        // Insertar 12 usuarios fuerza múltiples divisiones (splits) en un BTree de orden 5
        for (int i = 1; i <= 12; ++i) {
            std::string uname = "user_" + std::to_string(100 + i);
            repo.insert(User(uname, "hash_" + std::to_string(i)));
        }

        auto found = repo.findByUsername("user_107");
        ASSERT_TRUE(found.has_value());
        EXPECT_EQ(std::string(found->password), "hash_7");
        EXPECT_FALSE(repo.findByUsername("inexistente").has_value());

        found->used_bytes = 2048;
        EXPECT_TRUE(repo.update(*found));
        EXPECT_FALSE(repo.update(User("fantasma", "hash")));
    }

    // Reabrir desde disco para validar persistencia real
    {
        BTreeUserRepository reopened(tempFile.string());
        auto persisted = reopened.findByUsername("user_107");
        ASSERT_TRUE(persisted.has_value());
        EXPECT_EQ(persisted->used_bytes, 2048u);
    }

    fs::remove(tempFile);
}

// ============================================================================
// 3. Pruebas de Lógica de Negocio (UserService)
// ============================================================================
TEST(UserServiceTest, RegisterLoginDuplicateAndReactivationFlow) {
    FakeUserRepository repo;
    UserService service(repo);

    auto badUser = service.registerUser("bad user", "1234");
    EXPECT_EQ(badUser.status_code, 400);

    auto badPass = service.registerUser("kevin", "");
    EXPECT_EQ(badPass.status_code, 400);

    auto created = service.registerUser("kevin", "pass123");
    ASSERT_TRUE(created.ok());
    EXPECT_EQ(created.status_code, 201);
    EXPECT_EQ(created.data->quota_bytes, User::storage_quota);

    auto dup = service.registerUser("kevin", "pass123");
    EXPECT_EQ(dup.status_code, 409);

    auto okLogin = service.login("kevin", "pass123");
    ASSERT_TRUE(okLogin.ok());
    EXPECT_EQ(okLogin.data->username, "kevin");

    EXPECT_EQ(service.login("kevin", "wrong").status_code, 401);
    EXPECT_EQ(service.login("bad user", "pass123").status_code, 401);

    // Borrado lógico y reactivación
    ASSERT_TRUE(service.deleteUser("kevin").ok());
    EXPECT_EQ(service.login("kevin", "pass123").status_code, 401);
    EXPECT_EQ(service.getProfile("kevin").status_code, 404);

    auto reactivated = service.registerUser("kevin", "newpass");
    EXPECT_EQ(reactivated.status_code, 201);
    EXPECT_TRUE(service.login("kevin", "newpass").ok());
}

TEST(UserServiceTest, PasswordUpdateAndQuotaBoundaries) {
    FakeUserRepository repo;
    UserService service(repo);
    service.registerUser("saul", "oldpass");

    EXPECT_EQ(service.updatePassword("saul", "").status_code, 400);
    EXPECT_EQ(service.updatePassword("ghost", "newpass").status_code, 404);
    ASSERT_TRUE(service.updatePassword("saul", "newpass").ok());
    EXPECT_TRUE(service.login("saul", "newpass").ok());

    auto q1 = service.updateQuota("saul", 5000);
    ASSERT_TRUE(q1.ok());
    EXPECT_EQ(q1.data->used_bytes, 5000u);
    EXPECT_EQ(q1.data->available_bytes, User::storage_quota - 5000u);

    // Exceder cuota debe devolver 403
    auto qExceed = service.updateQuota("saul", static_cast<long long>(User::storage_quota));
    EXPECT_EQ(qExceed.status_code, 403);

    // Restar más de lo usado debe dejar used_bytes en 0
    auto qFloor = service.updateQuota("saul", -999999);
    ASSERT_TRUE(qFloor.ok());
    EXPECT_EQ(qFloor.data->used_bytes, 0u);
}

// ============================================================================
// 4. Pruebas de Rutas HTTP (UserController sin sockets)
// ============================================================================
class UserControllerTest : public ::testing::Test {
protected:
    FakeUserRepository repo;
    UserService service{repo};
    UserController controller{service};
    crow::App<HttpMetricsMiddleware, crow::CORSHandler> app;

    void SetUp() override {
        auto meter = opentelemetry::metrics::Provider::GetMeterProvider()->GetMeter("users-test");
        app.get_middleware<HttpMetricsMiddleware>().init(meter);
        controller.registerRoutes(app);
        app.validate();
    }

    crow::response sendRequest(crow::HTTPMethod method, const std::string& url, const std::string& body = "") {
        crow::request req;
        crow::response res;
        req.method = method;
        req.url = url;
        req.body = body;
        app.handle_full(req, res);
        return res;
    }
};

TEST_F(UserControllerTest, FullHttpLifecycle) {
    auto health = sendRequest(crow::HTTPMethod::GET, "/health");
    EXPECT_EQ(health.code, 200);

    auto badJson = sendRequest(crow::HTTPMethod::POST, "/register", "{invalid");
    EXPECT_EQ(badJson.code, 400);

    auto reg = sendRequest(crow::HTTPMethod::POST, "/register", R"({"username":"kyle","password":"abc"})");
    EXPECT_EQ(reg.code, 201);

    auto login = sendRequest(crow::HTTPMethod::POST, "/login", R"({"username":"kyle","password":"abc"})");
    EXPECT_EQ(login.code, 200);

    auto profile = sendRequest(crow::HTTPMethod::GET, "/users/kyle");
    EXPECT_EQ(profile.code, 200);

    auto forbiddenQuota = sendRequest(crow::HTTPMethod::PUT, "/users/kyle", R"({"max_quota_bytes":999999})");
    EXPECT_EQ(forbiddenQuota.code, 403);

    auto updatePass = sendRequest(crow::HTTPMethod::PUT, "/users/kyle", R"({"password":"xyz"})");
    EXPECT_EQ(updatePass.code, 200);

    auto getQuota = sendRequest(crow::HTTPMethod::GET, "/users/kyle/quota");
    EXPECT_EQ(getQuota.code, 200);

    auto patchQuota = sendRequest(crow::HTTPMethod::PATCH, "/users/kyle/quota", R"({"delta_bytes":1024})");
    EXPECT_EQ(patchQuota.code, 200);

    auto del = sendRequest(crow::HTTPMethod::DELETE, "/users/kyle");
    EXPECT_EQ(del.code, 200);

}
// ============================================================================
// 5. Pruebas de Concurrencia, Configuración y Replicación en users-api
// ============================================================================
TEST(UsersInfrastructureTest, SynchronizedRepositoryDelegatesThreadSafely) {
    fs::path tempSnapshot = fs::temp_directory_path() / "tecflix_sync_repo_test.bin";
    fs::remove(tempSnapshot);
    {
        std::ofstream out(tempSnapshot, std::ios::binary);
        out << "snapshot-bytes";
    }

    FakeUserRepository baseRepo;
    SynchronizedUserRepository syncRepo(baseRepo, tempSnapshot.string());

    User u("kevin_sync", "hash_sync");
    syncRepo.insert(u);

    auto found = syncRepo.findByUsername("kevin_sync");
    ASSERT_TRUE(found.has_value());
    EXPECT_EQ(std::string(found->password), "hash_sync");

    found->used_bytes = 4096;
    EXPECT_TRUE(syncRepo.update(*found));
    EXPECT_FALSE(syncRepo.update(User("no_existe", "hash")));
    EXPECT_EQ(syncRepo.readSnapshot(), "snapshot-bytes");

    fs::remove(tempSnapshot);
}

TEST(UsersInfrastructureTest, UserCodecSerializesAndDeserializesRoundTrip) {
    User original("kyle_codec", "secret_hash");
    original.max_quota_bytes = 5000000;
    original.used_bytes = 12345;
    original.active = false;

    const std::string encoded = UserCodec::toJson(original);
    const auto decoded = UserCodec::fromJson(encoded);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(std::string(decoded->username), "kyle_codec");
    EXPECT_EQ(std::string(decoded->password), "secret_hash");
    EXPECT_EQ(decoded->max_quota_bytes, 5000000u);
    EXPECT_EQ(decoded->used_bytes, 12345u);
    EXPECT_FALSE(decoded->active);

    EXPECT_FALSE(UserCodec::fromJson("{bad-json").has_value());
    EXPECT_FALSE(UserCodec::fromJson(R"({"username":"solo"})").has_value());
}

TEST(UsersInfrastructureTest, ServerConfigLoadsDefaults) {
    const ServerConfig cfg = ServerConfig::fromEnvironment();
    EXPECT_GT(cfg.port(), 0);
    EXPECT_FALSE(cfg.dataFile().empty());
    EXPECT_FALSE(cfg.isReplica());
}

TEST(UsersInfrastructureTest, ReplicationControllerAndClientHandleReplicaSync) {
    fs::path tempSnapshot = fs::temp_directory_path() / "tecflix_rep_ctrl_test.bin";
    fs::remove(tempSnapshot);
    {
        std::ofstream out(tempSnapshot, std::ios::binary);
        out << "replica-data";
    }

    FakeUserRepository primaryRepo;
    SynchronizedUserRepository syncRepo(primaryRepo, tempSnapshot.string());

    crow::App<HttpMetricsMiddleware, crow::CORSHandler> replicaApp;
    ReplicationController repController(syncRepo, true);
    repController.registerRoutes(replicaApp);
    replicaApp.validate();

    // POST /internal/replicate válido
    User u("yael_rep", "pass_rep");
    crow::request req;
    crow::response res;
    req.method = crow::HTTPMethod::POST;
    req.url = "/internal/replicate";
    req.body = UserCodec::toJson(u);
    replicaApp.handle_full(req, res);
    EXPECT_EQ(res.code, 200);
    EXPECT_TRUE(syncRepo.findByUsername("yael_rep").has_value());

    // POST /internal/replicate con JSON inválido -> 400
    crow::request badReq;
    crow::response badRes;
    badReq.method = crow::HTTPMethod::POST;
    badReq.url = "/internal/replicate";
    badReq.body = "invalid-payload";
    replicaApp.handle_full(badReq, badRes);
    EXPECT_EQ(badRes.code, 400);

    // GET /internal/snapshot devuelve el binario
    crow::request snapReq;
    crow::response snapRes;
    snapReq.method = crow::HTTPMethod::GET;
    snapReq.url = "/internal/snapshot";
    replicaApp.handle_full(snapReq, snapRes);
    EXPECT_EQ(snapRes.code, 200);
    EXPECT_EQ(snapRes.body, "replica-data");

    // ReplicatingUserRepository y ReplicationClient con peer inalcanzable
    ReplicationClient client("http://127.0.0.1:59999");
    EXPECT_FALSE(client.sendUser(u));
    EXPECT_FALSE(client.downloadSnapshot((tempSnapshot.string() + ".dl")));

    ReplicatingUserRepository replicatingRepo(syncRepo, client);
    replicatingRepo.insert(User("local_user", "hash1"));
    auto persisted = replicatingRepo.findByUsername("local_user");
    ASSERT_TRUE(persisted.has_value());
    persisted->used_bytes = 512;
    EXPECT_TRUE(replicatingRepo.update(*persisted));

    fs::remove(tempSnapshot);
}