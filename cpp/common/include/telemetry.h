#pragma once

#include <memory>
#include <string>

#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/sdk/trace/tracer_provider.h"
#include "opentelemetry/trace/tracer.h"

// Configura OpenTelemetry para un servicio de Tecflix.
// Al crearse inicia el envío de trazas al colector (OTLP por HTTP);
// al destruirse envía los datos pendientes y libera los recursos.
class Telemetry {
public:
    explicit Telemetry(const std::string& serviceName);
    ~Telemetry();

    Telemetry(const Telemetry&) = delete;
    Telemetry& operator=(const Telemetry&) = delete;

    opentelemetry::nostd::shared_ptr<opentelemetry::trace::Tracer> getTracer() const;

private:
    std::string serviceName_;
    std::shared_ptr<opentelemetry::sdk::trace::TracerProvider> provider_;
};