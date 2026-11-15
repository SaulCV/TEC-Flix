import { trace } from '@opentelemetry/api';
import { WebTracerProvider } from '@opentelemetry/sdk-trace-web';
import { BatchSpanProcessor } from '@opentelemetry/sdk-trace-base';
import { OTLPTraceExporter } from '@opentelemetry/exporter-trace-otlp-http';
import { resourceFromAttributes } from '@opentelemetry/resources';
import { ATTR_SERVICE_NAME } from '@opentelemetry/semantic-conventions';
import { registerInstrumentations } from '@opentelemetry/instrumentation';
import { FetchInstrumentation } from '@opentelemetry/instrumentation-fetch';

// Dirección del colector (Aspire). Se puede cambiar con la variable VITE_OTLP_ENDPOINT.
const OTLP_URL = import.meta.env.VITE_OTLP_ENDPOINT ?? 'http://localhost:4318/v1/traces';
const SERVICE_NAME = 'web';

// Configura OpenTelemetry en el navegador: registra el arranque de la app
// y mide todas las llamadas fetch que la app hace a las APIs.
export function iniciarTelemetria(): void {
  const provider = new WebTracerProvider({
    resource: resourceFromAttributes({ [ATTR_SERVICE_NAME]: SERVICE_NAME }),
    spanProcessors: [new BatchSpanProcessor(new OTLPTraceExporter({ url: OTLP_URL }))],
  });

  provider.register();

  registerInstrumentations({
    instrumentations: [new FetchInstrumentation()],
  });

  trace.getTracer(SERVICE_NAME).startSpan('web.startup').end();
}