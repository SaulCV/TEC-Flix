#pragma once

#include "crow.h"
#include "crow/middlewares/cors.h"
#ifdef DELETE
#undef DELETE
#endif

#include "http_metrics_middleware.h"
#include "service/UserService.hpp"

class UserController {
public:
    explicit UserController(UserService& service);
    void registerRoutes(crow::App<HttpMetricsMiddleware, crow::CORSHandler>& app);

private:
    UserService& service_;
};