#include <iostream>

#include "telemetry.h"

int main() {
    Telemetry telemetry("streaming-api");

    auto span = telemetry.getTracer()->StartSpan("streaming-api.startup");
    std::cout << "Tecflix - API de Streaming" << std::endl;
    span->End();
    
    return 0;
}
