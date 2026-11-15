#pragma once

#include "../models/VideoMetadata.hpp"
#include <optional>
#include <string>

class VideoValidator {
public:
    static bool isValidObjectId(const std::string& id);
    static std::optional<std::string> normalizeAccessState(const std::string& raw);
    static bool isValidSortField(const std::string& field);
    static std::optional<int> parseSortDirection(const std::string& order);
    static std::optional<std::string> validateCreateInput(CreateVideoInput& input);
    static std::optional<std::string> validateUpdateInput(UpdateVideoInput& input);
};