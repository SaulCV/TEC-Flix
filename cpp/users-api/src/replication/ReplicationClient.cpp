#include "replication/ReplicationClient.hpp"

#include "replication/UserCodec.hpp"

#include <httplib.h>

#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace {
constexpr int kHttpOk = 200;
constexpr time_t kConnectTimeoutSeconds = 2;
constexpr time_t kReadTimeoutSeconds = 10;
const char* const kJsonContentType = "application/json";
const char* const kTempSuffix = ".tmp";

void configureTimeouts(httplib::Client& client) {
    client.set_connection_timeout(kConnectTimeoutSeconds, 0);
    client.set_read_timeout(kReadTimeoutSeconds, 0);
}
}  // namespace

ReplicationClient::ReplicationClient(std::string baseUrl) : baseUrl_(std::move(baseUrl)) {}

bool ReplicationClient::sendUser(const User& user) {
    httplib::Client client(baseUrl_);
    configureTimeouts(client);
    const auto result = client.Post("/internal/replicate", UserCodec::toJson(user), kJsonContentType);
    return result && result->status == kHttpOk;
}

bool ReplicationClient::downloadSnapshot(const std::string& targetPath) {
    httplib::Client client(baseUrl_);
    configureTimeouts(client);
    const auto result = client.Get("/internal/snapshot");
    if (!result || result->status != kHttpOk) {
        return false;
    }

    // Se escribe a un archivo temporal y luego se renombra: nunca queda un archivo a medias
    const std::string tempPath = targetPath + kTempSuffix;
    {
        std::ofstream out(tempPath, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(result->body.data(), static_cast<std::streamsize>(result->body.size()));
        if (!out) {
            return false;
        }
    }
    std::error_code error;
    std::filesystem::rename(tempPath, targetPath, error);
    return !error;
}
