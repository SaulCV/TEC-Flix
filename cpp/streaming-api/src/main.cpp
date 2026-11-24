#include "crow.h"
#include "streaming/UploadConfig.hpp"
#include "streaming/UploadValidator.hpp"

namespace {

crow::response makeErrorResponse(int status, const char* error,
                                 std::uint64_t maxBytes = 0) {
    crow::json::wvalue body;
    body["error"] = error;
    if (status == 413) {
        body["max_bytes"] = maxBytes;
    }
    crow::response response(status, body.dump());
    response.set_header("Content-Type", "application/json");
    return response;
}

} // namespace

int main() {
    const tecflix::streaming::UploadConfig config =
        tecflix::streaming::UploadConfig::fromEnvironment();
    const tecflix::streaming::UploadValidator validator(config.maxVideoBytes());
    crow::SimpleApp app;

    CROW_ROUTE(app, "/users/<string>/videos").methods("POST"_method)
    ([&validator, maxBytes = config.maxVideoBytes()](const crow::request& request,
                                                      std::string userId) {
        using tecflix::streaming::UploadError;
        using tecflix::streaming::UploadValidator;

        const UploadError lengthError =
            validator.checkContentLength(request.get_header_value("Content-Length"));
        if (lengthError != UploadError::None) {
            return makeErrorResponse(UploadValidator::httpStatusFor(lengthError),
                                     UploadValidator::errorNameFor(lengthError), maxBytes);
        }

        const UploadError userError = validator.checkUserId(userId);
        if (userError != UploadError::None) {
            return makeErrorResponse(UploadValidator::httpStatusFor(userError),
                                     UploadValidator::errorNameFor(userError), maxBytes);
        }

        const auto filePart = UploadValidator::parseFilePart(
            request.get_header_value("Content-Type"), request.body);
        const UploadError partError = validator.checkFilePart(filePart);
        if (partError != UploadError::None) {
            return makeErrorResponse(UploadValidator::httpStatusFor(partError),
                                     UploadValidator::errorNameFor(partError), maxBytes);
        }

        const UploadError extensionError = validator.checkExtension(filePart.filename);
        if (extensionError != UploadError::None) {
            return makeErrorResponse(UploadValidator::httpStatusFor(extensionError),
                                     UploadValidator::errorNameFor(extensionError), maxBytes);
        }

        const UploadError sizeError = validator.checkFileSize(filePart.content.size());
        if (sizeError != UploadError::None) {
            return makeErrorResponse(UploadValidator::httpStatusFor(sizeError),
                                     UploadValidator::errorNameFor(sizeError), maxBytes);
        }

        return makeErrorResponse(501, "upload_not_implemented");
    });

    app.port(config.port()).multithreaded().run();
    return 0;
}
