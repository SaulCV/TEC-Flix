import { beforeEach, describe, expect, it, vi } from 'vitest';

const mocks = vi.hoisted(() => {
  const endSpan = vi.fn();
  const startSpan = vi.fn(() => ({ end: endSpan }));
  const getTracer = vi.fn(() => ({ startSpan }));
  const registerProvider = vi.fn();
  const registerInstrumentations = vi.fn();
  const WebTracerProvider = vi.fn(function WebTracerProviderMock() {
    return { register: registerProvider };
  });
  const BatchSpanProcessor = vi.fn();
  const OTLPTraceExporter = vi.fn();
  const resourceFromAttributes = vi.fn((attrs: unknown) => attrs);
  const FetchInstrumentation = vi.fn();

  return {
    endSpan,
    startSpan,
    getTracer,
    registerProvider,
    registerInstrumentations,
    WebTracerProvider,
    BatchSpanProcessor,
    OTLPTraceExporter,
    resourceFromAttributes,
    FetchInstrumentation,
  };
});

vi.mock('@opentelemetry/api', () => ({
  trace: { getTracer: mocks.getTracer },
}));

vi.mock('@opentelemetry/sdk-trace-web', () => ({
  WebTracerProvider: mocks.WebTracerProvider,
}));

vi.mock('@opentelemetry/sdk-trace-base', () => ({
  BatchSpanProcessor: mocks.BatchSpanProcessor,
}));

vi.mock('@opentelemetry/exporter-trace-otlp-http', () => ({
  OTLPTraceExporter: mocks.OTLPTraceExporter,
}));

vi.mock('@opentelemetry/resources', () => ({
  resourceFromAttributes: mocks.resourceFromAttributes,
}));

vi.mock('@opentelemetry/semantic-conventions', () => ({
  ATTR_SERVICE_NAME: 'service.name',
}));

vi.mock('@opentelemetry/instrumentation', () => ({
  registerInstrumentations: mocks.registerInstrumentations,
}));

vi.mock('@opentelemetry/instrumentation-fetch', () => ({
  FetchInstrumentation: mocks.FetchInstrumentation,
}));

import { iniciarTelemetria } from './telemetry';

describe('iniciarTelemetria', () => {
  beforeEach(() => {
    vi.clearAllMocks();
  });

  it('inicializa el proveedor OTLP, instrumenta fetch y registra el span de arranque', () => {
    iniciarTelemetria();

    expect(mocks.OTLPTraceExporter).toHaveBeenCalledWith({
      url: 'http://localhost:4318/v1/traces',
    });
    expect(mocks.BatchSpanProcessor).toHaveBeenCalledTimes(1);
    expect(mocks.WebTracerProvider).toHaveBeenCalledTimes(1);
    expect(mocks.registerProvider).toHaveBeenCalledTimes(1);
    expect(mocks.registerInstrumentations).toHaveBeenCalledTimes(1);
    expect(mocks.getTracer).toHaveBeenCalledWith('web');
    expect(mocks.startSpan).toHaveBeenCalledWith('web.startup');
    expect(mocks.endSpan).toHaveBeenCalledTimes(1);
  });
});