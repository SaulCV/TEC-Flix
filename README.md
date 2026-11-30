# TEC-Flix

Sistema de streaming de videos creado con React, TypeScript, servicios REST en C++, MongoDB y MPEG-DASH.

## Componentes

### Aplicación web

La aplicación de `node/web` usa React, TypeScript y Vite. Permite:

- Registrar usuarios e iniciar sesión.
- Consultar el catálogo de videos públicos y los asociados al usuario; ordenar por título, autor o fecha de carga y paginar los resultados.
- Subir videos, definir su visibilidad y agregar tema y etiquetas.
- Editar o eliminar la metadata de las publicaciones propias.
- Reproducir videos con Shaka Player mediante una URL MPEG-DASH.

Al subir un video, la web envía primero el archivo a Streaming y luego crea su registro en Metadata. Si el archivo se carga correctamente pero no se puede crear el registro, la web informa que el archivo quedó almacenado y muestra el error de metadata.

Para iniciar la web en desarrollo:

```bash
cd node/web
npm ci
npm run dev
```

Por defecto, la aplicación se conecta a Users en `http://localhost:18080`, Metadata en `http://localhost:18081` y Streaming en `http://localhost:18082`. Las direcciones se pueden reemplazar en `node/web/.env.local` mediante `VITE_USERS_API_URL`, `VITE_METADATA_API_URL` y `VITE_STREAMING_API_URL`.

### API de usuarios

Servicio REST en C++ que permite registrar, autenticar, consultar, actualizar y eliminar usuarios. Persiste los usuarios en un archivo binario y utiliza un árbol B para las búsquedas. Cada cuenta recibe una cuota fija de 1 GiB; la API expone la cuota máxima, el espacio usado y el disponible.

### API de metadata

Servicio REST en C++ que almacena en MongoDB los datos de los videos: título, autor, duración, fecha de carga, tema, etiquetas, visibilidad y URL de transmisión. Ofrece operaciones para crear, consultar, actualizar y eliminar metadata. El catálogo filtra los videos públicos y los del usuario indicado, y realiza ordenamiento y paginación en el servidor.

### API de streaming

Servicio REST en C++ que recibe cargas `multipart/form-data` y admite archivos `.mp4`, `.webm`, `.mov` y `.mkv`. El tamaño máximo predeterminado es 64 MiB (`STREAMING_MAX_VIDEO_BYTES`). Antes de guardar el archivo, solicita a Users la reserva de espacio de la cuota; si el almacenamiento o la transcodificación fallan, intenta compensar esa reserva.

Tras guardar el original, el servicio ejecuta FFmpeg y genera el manifiesto y los segmentos MPEG-DASH. El reproductor obtiene estos recursos mediante:

```text
GET /users/<user_id>/videos/<video_id>/dash/<filename>
```

La carga, transcodificación y entrega de recursos utilizan `STREAMING_STORAGE_ROOT` como raíz de almacenamiento. Otras variables configurables incluyen `STREAMING_PORT`, `STREAMING_MAX_VIDEO_BYTES`, `USERS_API_BASE_URL` y `STREAMING_QUOTA_TIMEOUT_MS`.

## Observabilidad

Los servicios C++ y la aplicación web envían telemetría mediante OpenTelemetry. El colector recibe datos OTLP y los distribuye a Aspire para trazas y a Prometheus/Grafana para métricas. Se registran métricas de proceso (CPU y memoria), estado de servicios, duración de peticiones HTTP y errores según el código de respuesta.

Para iniciar el stack de observabilidad:

```bash
docker compose -f observability/docker-compose.yml up -d
```

Interfaces locales: Grafana `http://localhost:3000`, Prometheus `http://localhost:9090` y Aspire Dashboard `http://localhost:18888`.

## Despliegue

### Una máquina

El compose principal ejecuta las APIs, un replica set de MongoDB y Nginx como balanceador:

```bash
docker compose -f deploy/docker-compose.yml up -d --build
```

La aplicación web se inicia por separado con los pasos de la sección anterior.

### Dos máquinas

`deploy/multinodo/maquina-a.yml` y `deploy/multinodo/maquina-b.yml` distribuyen las APIs y los nodos de MongoDB entre dos equipos. Para configurarlo:

1. Copiar `deploy/multinodo/.env.example` como `deploy/multinodo/.env` en ambos equipos y completar las direcciones IP y los datos del recurso compartido de videos.
2. Desde la raíz del repositorio, iniciar `maquina-a.yml` en A y `maquina-b.yml` en B:

   ```bash
   docker compose --env-file deploy/multinodo/.env -f deploy/multinodo/maquina-a.yml up -d
   docker compose --env-file deploy/multinodo/.env -f deploy/multinodo/maquina-b.yml up -d
   ```

3. Con ambos equipos activos, inicializar el replica set desde A:

   ```bash
   bash deploy/multinodo/iniciar-replica.sh
   ```

## Pruebas y automatización

- Las pruebas unitarias de C++ están en los directorios `cpp/*/tests` y utilizan GoogleTest.
- Las pruebas funcionales de la web están en `tests/e2e` y utilizan Playwright. Para ejecutarlas localmente:

  ```bash
  cd node/web
  npm ci
  cd ../../tests/e2e
  npm ci
  npx playwright install chromium firefox
  npx playwright test
  ```

- Las pruebas de carga están en `tests/load`. El escenario de k6 simula usuarios concurrentes que inician sesión, consultan el catálogo y solicitan su perfil. `correr-estres.sh` ejecuta la prueba por escalones y guarda resultados con métricas de rendimiento.
- GitHub Actions compila los servicios C++, construye la web, valida la configuración de observabilidad y ejecuta las pruebas Playwright.

## Estructura principal

```text
cpp/
  common/          Telemetría y utilidades compartidas
  users-api/       API de usuarios y árbol B
  metadata-api/    API de metadata y repositorio MongoDB
  streaming-api/   Carga, cuota, FFmpeg y entrega DASH
node/web/          Aplicación React + TypeScript
observability/     OpenTelemetry Collector, Prometheus y Grafana
deploy/            Docker Compose, Nginx y despliegue multinodo
tests/
  e2e/             Pruebas funcionales Playwright
  load/            Escenarios y resultados de pruebas de carga
```
