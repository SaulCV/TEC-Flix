#pragma once

#include "../service/MetadataService.hpp"
#include "crow.h"
#include "crow/middlewares/cors.h"

class MetadataController {
public:
    explicit MetadataController(MetadataService& service);
    void registerRoutes(crow::App<crow::CORSHandler>& app);

private:
    MetadataService& service_;
};