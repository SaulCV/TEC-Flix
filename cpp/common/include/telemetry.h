#pragma once

#include <memory>
#include <string>
#include <vector>

#include "opentelemetry/metrics/async_instruments.h"
#include "opentelemetry/metrics/meter.h"
#include "opentelemetry/nostd/shared_ptr.h"
#include "opentelemetry/sdk/metrics/meter_provider.h"
#include "opentelemetry/sdk/trace/tracer_provider.h"
#include "opentelemetry/trace/tracer.h"

// Configura OpenTelemetry para un servicio de Tecflix.
// Al crearse inicia el envío de trazas y métricas al colector (OTLP por HTTP)
// y registra las métricas de recursos (CPU, memoria) y de salud del servicio.
// Al destruirse envía los datos pendientes y libera los recursos.
class Telemetry {
public:
    explicit Telemetry(const std::string& serviceName);
    ~Telemetry();

    Telemetry(const Telemetry&) = delete;
    Telemetry& operator=(const Telemetry&) = delete;

    opentelemetry::nostd::shared_ptr<opentelemetry::trace::Tracer> getTracer() const;
    opentelemetry::nostd::shared_ptr<opentelemetry::metrics::Meter> getMeter() const;

private:
    void registerProcessMetrics();

    std::string serviceName_;
    std::shared_ptr<opentelemetry::sdk::trace::TracerProvider> tracerProvider_;
    std::shared_ptr<opentelemetry::sdk::metrics::MeterProvider> meterProvider_;
    std::vector<opentelemetry::nostd::shared_ptr<opentelemetry::metrics::ObservableInstrument>> observables_;
};