#include <iostream>

#include "telemetry.h"

int main() {
    Telemetry telemetry("users-api");

    auto span = telemetry.getTracer()->StartSpan("users-api.startup");
    std::cout << "Tecflix - API de Usuarios" << std::endl;
    span->End();

    return 0;
}
