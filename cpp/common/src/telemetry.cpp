#include "telemetry.h"

#include "opentelemetry/exporters/otlp/otlp_http_exporter_factory.h"
#include "opentelemetry/exporters/otlp/otlp_http_exporter_options.h"
#include "opentelemetry/sdk/resource/resource.h"
#include "opentelemetry/sdk/trace/batch_span_processor_factory.h"
#include "opentelemetry/sdk/trace/batch_span_processor_options.h"
#include "opentelemetry/sdk/trace/tracer_provider_factory.h"
#include "opentelemetry/trace/provider.h"

namespace otlp = opentelemetry::exporter::otlp;
namespace trace_sdk = opentelemetry::sdk::trace;
namespace trace_api = opentelemetry::trace;
namespace resource_sdk = opentelemetry::sdk::resource;

Telemetry::Telemetry(const std::string& serviceName) : serviceName_(serviceName) {
    // Usa la variable OTEL_EXPORTER_OTLP_ENDPOINT si existe;
    // si no, envía a http://localhost:4318 (puerto del dashboard Aspire).
    otlp::OtlpHttpExporterOptions exporterOptions;
    auto exporter = otlp::OtlpHttpExporterFactory::Create(exporterOptions);

    trace_sdk::BatchSpanProcessorOptions processorOptions;
    auto processor = trace_sdk::BatchSpanProcessorFactory::Create(std::move(exporter), processorOptions);

    auto resource = resource_sdk::Resource::Create({{"service.name", serviceName_}});

    provider_ = trace_sdk::TracerProviderFactory::Create(std::move(processor), resource);

    std::shared_ptr<trace_api::TracerProvider> apiProvider = provider_;
    trace_api::Provider::SetTracerProvider(apiProvider);
}

Telemetry::~Telemetry() {
    if (provider_) {
        provider_->ForceFlush();
        provider_->Shutdown();
    }
    std::shared_ptr<trace_api::TracerProvider> noProvider;
    trace_api::Provider::SetTracerProvider(noProvider);
}

opentelemetry::nostd::shared_ptr<trace_api::Tracer> Telemetry::getTracer() const {
    return provider_->GetTracer(serviceName_);
}