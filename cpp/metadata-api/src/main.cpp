#include <iostream>

#include "telemetry.h"

int main() {
    Telemetry telemetry("metadata-api");

    auto span = telemetry.getTracer()->StartSpan("metadata-api.startup");
    std::cout << "Tecflix - API de Metadata" << std::endl;
    span->End();

    return 0;
}
