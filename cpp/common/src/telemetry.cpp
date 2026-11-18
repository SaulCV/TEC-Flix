#include "telemetry.h"

#include <chrono>
#include <cstdint>

#include "opentelemetry/exporters/otlp/otlp_http_exporter_factory.h"
#include "opentelemetry/exporters/otlp/otlp_http_exporter_options.h"
#include "opentelemetry/exporters/otlp/otlp_http_metric_exporter_factory.h"
#include "opentelemetry/exporters/otlp/otlp_http_metric_exporter_options.h"
#include "opentelemetry/metrics/observer_result.h"
#include "opentelemetry/metrics/provider.h"
#include "opentelemetry/nostd/variant.h"
#include "opentelemetry/sdk/metrics/export/periodic_exporting_metric_reader_factory.h"
#include "opentelemetry/sdk/metrics/export/periodic_exporting_metric_reader_options.h"
#include "opentelemetry/sdk/metrics/meter_provider_factory.h"
#include "opentelemetry/sdk/metrics/view/view_registry_factory.h"
#include "opentelemetry/sdk/resource/resource.h"
#include "opentelemetry/sdk/trace/batch_span_processor_factory.h"
#include "opentelemetry/sdk/trace/batch_span_processor_options.h"
#include "opentelemetry/sdk/trace/tracer_provider_factory.h"
#include "opentelemetry/trace/provider.h"
#include "opentelemetry/sdk/metrics/aggregation/aggregation_config.h"
#include "opentelemetry/sdk/metrics/instruments.h"
#include "opentelemetry/sdk/metrics/view/instrument_selector_factory.h"
#include "opentelemetry/sdk/metrics/view/meter_selector_factory.h"
#include "opentelemetry/sdk/metrics/view/view_factory.h"
#include "process_stats.h"

namespace otlp = opentelemetry::exporter::otlp;
namespace trace_sdk = opentelemetry::sdk::trace;
namespace trace_api = opentelemetry::trace;
namespace metrics_sdk = opentelemetry::sdk::metrics;
namespace metrics_api = opentelemetry::metrics;
namespace resource_sdk = opentelemetry::sdk::resource;
namespace nostd = opentelemetry::nostd;

namespace {
constexpr std::chrono::milliseconds kMetricExportInterval{5000};
constexpr std::chrono::milliseconds kMetricExportTimeout{2000};
constexpr int64_t kServiceUp = 1;
// Rangos (en ms) del histograma de latencia HTTP: finos para peticiones rápidas
// y amplios para detectar peticiones muy lentas.
const std::vector<double> kLatencyBucketsMs = {
    0.25, 0.5, 1, 2.5, 5, 10, 25, 50, 100, 250, 500, 1000, 2500, 5000, 10000, 30000};

// Entrega un valor al resultado de una métrica asíncrona, según su tipo (entero o decimal).
template <typename T>
void observe(metrics_api::ObserverResult result, T value) {
    using ResultPtr = nostd::shared_ptr<metrics_api::ObserverResultT<T>>;
    if (nostd::holds_alternative<ResultPtr>(result)) {
        nostd::get<ResultPtr>(result)->Observe(value);
    }
}

void observeMemory(metrics_api::ObserverResult result, void* /*state*/) {
    observe<int64_t>(result, ProcessStats::residentMemoryBytes());
}

void observeCpuTime(metrics_api::ObserverResult result, void* /*state*/) {
    observe<double>(result, ProcessStats::cpuTimeSeconds());
}

void observeServiceUp(metrics_api::ObserverResult result, void* /*state*/) {
    observe<int64_t>(result, kServiceUp);
}
}  // namespace

Telemetry::Telemetry(const std::string& serviceName) : serviceName_(serviceName) {
    auto resource = resource_sdk::Resource::Create({{"service.name", serviceName_}});

    // Trazas: usan OTEL_EXPORTER_OTLP_ENDPOINT si existe; si no, http://localhost:4318
    otlp::OtlpHttpExporterOptions traceExporterOptions;
    auto traceExporter = otlp::OtlpHttpExporterFactory::Create(traceExporterOptions);
    trace_sdk::BatchSpanProcessorOptions processorOptions;
    auto processor = trace_sdk::BatchSpanProcessorFactory::Create(std::move(traceExporter), processorOptions);
    tracerProvider_ = trace_sdk::TracerProviderFactory::Create(std::move(processor), resource);

    std::shared_ptr<trace_api::TracerProvider> apiTracerProvider = tracerProvider_;
    trace_api::Provider::SetTracerProvider(apiTracerProvider);

    // Métricas: se envían periódicamente al colector
    otlp::OtlpHttpMetricExporterOptions metricExporterOptions;
    auto metricExporter = otlp::OtlpHttpMetricExporterFactory::Create(metricExporterOptions);
    metrics_sdk::PeriodicExportingMetricReaderOptions readerOptions;
    readerOptions.export_interval_millis = kMetricExportInterval;
    readerOptions.export_timeout_millis = kMetricExportTimeout;
    auto reader = metrics_sdk::PeriodicExportingMetricReaderFactory::Create(std::move(metricExporter), readerOptions);

    meterProvider_ = metrics_sdk::MeterProviderFactory::Create(metrics_sdk::ViewRegistryFactory::Create(), resource);
    meterProvider_->AddMetricReader(std::move(reader));

    // La métrica de latencia HTTP usa rangos personalizados (ver kLatencyBucketsMs)
    auto latencyConfig = std::make_shared<metrics_sdk::HistogramAggregationConfig>();
    latencyConfig->boundaries_ = kLatencyBucketsMs;
    meterProvider_->AddView(
        metrics_sdk::InstrumentSelectorFactory::Create(
            metrics_sdk::InstrumentType::kHistogram, "http.server.request.duration", "ms"),
        metrics_sdk::MeterSelectorFactory::Create(serviceName_, "", ""),
        metrics_sdk::ViewFactory::Create(
            "http.server.request.duration", "Duración de las peticiones HTTP atendidas",
            metrics_sdk::AggregationType::kHistogram, latencyConfig));

    std::shared_ptr<metrics_api::MeterProvider> apiMeterProvider = meterProvider_;
    metrics_api::Provider::SetMeterProvider(apiMeterProvider);

    registerProcessMetrics();
}

Telemetry::~Telemetry() {
    if (meterProvider_) {
        meterProvider_->ForceFlush();
        meterProvider_->Shutdown();
    }
    if (tracerProvider_) {
        tracerProvider_->ForceFlush();
        tracerProvider_->Shutdown();
    }
    observables_.clear();

    std::shared_ptr<metrics_api::MeterProvider> noMeterProvider;
    metrics_api::Provider::SetMeterProvider(noMeterProvider);
    std::shared_ptr<trace_api::TracerProvider> noTracerProvider;
    trace_api::Provider::SetTracerProvider(noTracerProvider);
}

opentelemetry::nostd::shared_ptr<trace_api::Tracer> Telemetry::getTracer() const {
    return tracerProvider_->GetTracer(serviceName_);
}

opentelemetry::nostd::shared_ptr<metrics_api::Meter> Telemetry::getMeter() const {
    return meterProvider_->GetMeter(serviceName_);
}

void Telemetry::registerProcessMetrics() {
    auto meter = getMeter();

    auto memory = meter->CreateInt64ObservableGauge(
        "process.memory.usage", "Memoria residente usada por el proceso", "By");
    memory->AddCallback(observeMemory, nullptr);

    auto cpuTime = meter->CreateDoubleObservableCounter(
        "process.cpu.time", "Tiempo de CPU usado por el proceso", "s");
    cpuTime->AddCallback(observeCpuTime, nullptr);

    auto serviceUp = meter->CreateInt64ObservableGauge(
        "tecflix.service.up", "Vale 1 mientras el servicio está activo", "");
    serviceUp->AddCallback(observeServiceUp, nullptr);

    observables_ = {memory, cpuTime, serviceUp};
}