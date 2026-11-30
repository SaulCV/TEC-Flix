/// <reference types="vite/client" />

interface ImportMetaEnv {
  readonly VITE_OTLP_ENDPOINT?: string;
  readonly VITE_USERS_API_URL?: string;
  readonly VITE_METADATA_API_URL?: string;
  readonly VITE_STREAMING_API_URL?: string;
}

interface ImportMeta {
  readonly env: ImportMetaEnv;
}