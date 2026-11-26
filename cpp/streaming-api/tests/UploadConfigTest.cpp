#include "streaming/UploadConfig.hpp"

#include <cstdlib>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

void setEnvironmentVariable(const std::string& name,
                            const std::optional<std::string>& value) {
#ifdef _WIN32
    _putenv_s(name.c_str(), value.has_value() ? value->c_str() : "");
#else
    if (value.has_value()) {
        setenv(name.c_str(), value->c_str(), 1);
    } else {
        unsetenv(name.c_str());
    }
#endif
}

class ScopedEnvironment final {
public:
    ScopedEnvironment(std::initializer_list<std::string> names) {
        for (const std::string& name : names) {
            const char* value = std::getenv(name.c_str());
            m_originals.emplace_back(
                name, value == nullptr ? std::nullopt
                                       : std::optional<std::string>(value));
        }
    }

    ~ScopedEnvironment() {
        for (const auto& [name, value] : m_originals) {
            setEnvironmentVariable(name, value);
        }
    }

    void set(const std::string& name, std::string value) {
        setEnvironmentVariable(name, value);
    }

private:
    std::vector<std::pair<std::string, std::optional<std::string>>> m_originals;
};

} // namespace

TEST(UploadConfigTest, DefaultsMatchTheApprovedSpecification) {
    const UploadConfig config = UploadConfig::withDefaults();

    EXPECT_EQ(config.port(), 18082);
    EXPECT_EQ(config.storageRoot(), "storage");
    EXPECT_EQ(config.usersApiBaseUrl(), "http://localhost:18080");
    EXPECT_EQ(config.maxVideoBytes(), 64ULL * 1024ULL * 1024ULL);
    EXPECT_EQ(config.quotaTimeout(), std::chrono::milliseconds(5000));
}

TEST(UploadConfigTest, ReadsAllSupportedEnvironmentVariables) {
    ScopedEnvironment environment({"STREAMING_PORT", "STREAMING_STORAGE_ROOT",
                                   "USERS_API_BASE_URL", "STREAMING_MAX_VIDEO_BYTES",
                                   "STREAMING_QUOTA_TIMEOUT_MS"});
    environment.set("STREAMING_PORT", "19001");
    environment.set("STREAMING_STORAGE_ROOT", "video-data");
    environment.set("USERS_API_BASE_URL", "http://127.0.0.1:19080");
    environment.set("STREAMING_MAX_VIDEO_BYTES", "2048");
    environment.set("STREAMING_QUOTA_TIMEOUT_MS", "250");

    const UploadConfig config = UploadConfig::fromEnvironment();

    EXPECT_EQ(config.port(), 19001);
    EXPECT_EQ(config.storageRoot(), "video-data");
    EXPECT_EQ(config.usersApiBaseUrl(), "http://127.0.0.1:19080");
    EXPECT_EQ(config.maxVideoBytes(), 2048);
    EXPECT_EQ(config.quotaTimeout(), std::chrono::milliseconds(250));
}

TEST(UploadConfigTest, InvalidNumericValuesUseDocumentedDefaults) {
    ScopedEnvironment environment({"STREAMING_PORT", "STREAMING_MAX_VIDEO_BYTES",
                                   "STREAMING_QUOTA_TIMEOUT_MS"});
    environment.set("STREAMING_PORT", "65536");
    environment.set("STREAMING_MAX_VIDEO_BYTES", "not-a-number");
    environment.set("STREAMING_QUOTA_TIMEOUT_MS", "18446744073709551615");

    const UploadConfig config = UploadConfig::fromEnvironment();

    EXPECT_EQ(config.port(), UploadConfig::kDefaultPort);
    EXPECT_EQ(config.maxVideoBytes(), UploadConfig::kDefaultMaxVideoBytes);
    EXPECT_EQ(config.quotaTimeout(),
              std::chrono::milliseconds(UploadConfig::kDefaultQuotaTimeoutMs));
}

} // namespace tecflix::streaming
