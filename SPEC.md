# SPEC — Tecflix

## Descripción
Tecflix es un sistema de streaming de video creado para el curso Algoritmos y Estructuras de Datos II (CE 2103) del TEC, II Semestre 2026.

En este sistema se le permitira a los usuarios poder subir videos, determinar si estos son publicos o privados y reproducirlos desde una aplicación web. Cada usuario tendra una cuota de almacenamiento fija; si llegara a alcanzarla no podra subir más videos 

El diseño y la implementación deben seguir el paradigma de programación orientada a objetos.

## Arquitectura
- **Módulo C++ (servicios backend, REST APIs):**
  - **API de Usuarios:** registrar, actualizar, consultar y eliminar usuarios. Guarda los datos en un archivo binario y usa un árbol B en disco para las búsquedas.
  - **API de Metadata:** gestiona autor, duración, fecha de carga, tema, título, etiquetas y visibilidad de los videos. Guarda los datos en MongoDB. Hace el ordenamiento (título, autor, fecha) y la paginación de los listados.
  - **API de Streaming:** recibe los videos subidos, los transcodifica con FFmpeg a MPEG-DASH y entrega los segmentos al reproductor.
- **Módulo Node.js (aplicación web):**
  - React + TypeScript. Formulario de registro e inicio de sesión, lista paginada y ordenable de videos (propios y públicos), subir/eliminar/editar videos y reproducirlos con Shaka Player o Dash.js.
- **Dashboard del sistema:**
  - Todos los componentes generan trazas y métricas con OpenTelemetry, visualizadas en Prometheus, Grafana, Aspire o similar: errores, salud, desempeño de cada componente y estadísticas generales.
- **Versión 2.0:**
  - Redundancia en dos máquinas para todos los componentes excepto la web, al menos 5 mejoras de performance medidas, pruebas de carga (1 vs 2 servidores, usuarios concurrentes), pruebas unitarias con cobertura ≥ 90% y pruebas funcionales con Playwright en el pipeline.

## Tecnologías
- C++17 + CMake; vcpkg para OpenTelemetry
- Crow (framework HTTP de las APIs en C++)
- Node.js 24, React + TypeScript (Vite)
- MongoDB 7 (replica set de 3 nodos en la V2.0)
- FFmpeg
- Shaka Player o Dash.js (por definir)
- OpenTelemetry: C++ en los servicios (clase Telemetry en /cpp/common) y JS 2.x en la web (no actualizar a 3.x sin migrar el código)
- Observabilidad: OpenTelemetry Collector 0.166.0, Prometheus 3.16.0, Grafana 13.3.1, Aspire Dashboard
- Nginx 1.28 (balanceador de carga en la V2.0)
- Docker y Docker Compose
- GoogleTest (pruebas unitarias C++), Playwright (pruebas funcionales)
- GitHub Actions (CI)

## Estructura de carpetas
- /cpp/users-api      → API de Usuarios
- /cpp/metadata-api   → API de Metadata
- /cpp/streaming-api  → API de Streaming
- /cpp/common         → código C++ compartido (HTTP, telemetría)
- /node/web           → aplicación web React + TypeScript
- /tests/e2e          → pruebas funcionales (Playwright)
- /tests/load         → pruebas de carga
- /docs               → documentación y diagramas
- /.github/workflows  → pipelines de CI
- /observability      → stack de observabilidad (colector, Prometheus, Grafana, Aspire) y el dashboard
- /deploy             → despliegue redundante con Docker (simulación en una máquina)
- /deploy/multinodo   → despliegue en 2 computadoras (un compose por máquina)

## Convenciones
- Ramas: main (estable), feature/nombre-tarea
- Solo se integra a main por Pull Request con el pipeline en verde
- Versiones 1.0 y 2.0 como tags o ramas aparte
- Commits descriptivos en español
- Código orientado a objetos; sin malas prácticas (código duplicado, números mágicos, variables globales, credenciales en el código)
- Configuración (puertos, URLs, credenciales) por variables de entorno
- Todo el equipo debe poder explicar cualquier parte del código generado con IA
- El paper del proyecto no se redacta con IA

## Selectores para pruebas E2E
Las pruebas E2E (Playwright) identifican los elementos por clases CSS fijas.
Estas clases no se renombran ni se eliminan al cambiar el diseño; los estilos usan otras clases.

| Elemento | Clase |
|---|---|
| Campo de nombre de usuario (clase conservada por compatibilidad) | login-email |
| Campo de contraseña | login-password |
| Botón de iniciar sesión | login-submit |
| Enlace a registro | register-link |
| Lista del catálogo | video-list |
| Tarjeta de cada video | video-card |
| Título del video | video-title |
| Autor del video | video-author |
| Selector de ordenamiento | sort-select |
| Paginación | pagination |

## Métricas del dashboard
Los servicios envían trazas y métricas por OTLP al OpenTelemetry Collector, que reparte:
trazas → Aspire (localhost:18888) y métricas → Prometheus (localhost:9090) → Grafana (localhost:3000).

| Área | Métrica | Tipo | Origen |
|---|---|---|---|
| Recursos | process.memory.usage (bytes) | Gauge | Servicios C++ |
| Recursos | process.cpu.time (segundos) | Counter | Servicios C++ |
| Latencia | http.server.request.duration (milisegundos), por método, ruta y código 
| Histogram | Middleware Crow |Histogram | Middleware Crow |
| Errores | Peticiones con código >= 400 y >= 500 (derivado de la métrica de latencia) | — | Middleware Crow |
| Salud | tecflix.service.up (1 = activo) | Gauge | Servicios C++ |

## Despliegue V2.0 (eliminar single points of failure)
Objetivo: que las APIs de Usuarios, Metadata y Streaming corran en al menos 2 máquinas, y que la caída de una instancia no detenga el sistema.

### Arquitectura
- **Nginx** reparte las peticiones entre las instancias de cada API y usa los mismos puertos que la V1.0 (18080 usuarios, 18081 metadata, 18082 streaming), así que la web no cambia.
- Si una instancia falla o responde 502/503/504, Nginx reintenta en la otra (`proxy_next_upstream`).
- **Separación de estado:** las APIs no guardan datos propios; el estado vive en servicios con su propia redundancia.

| Componente | Estado | Estrategia de redundancia |
|---|---|---|
| metadata-api | MongoDB | 2 instancias sin estado + MongoDB replica set (3 nodos, elección automática de primario) |
| users-api | Árbol B (`usuarios.bin`) | Primario + réplica con replicación asíncrona; Nginx envía escrituras solo al primario y reparte lecturas/login; la réplica arranca con una copia completa (`/internal/snapshot`). Si cae el primario, el login sigue y el registro no. |
| streaming-api | Archivos de video | 2 instancias con volumen compartido (simulación); almacenamiento compartido entre 2 máquinas pendiente |

### Cómo levantarlo
- Simulación en una máquina: `docker compose -f deploy/docker-compose.yml up -d --build`
- Dos computadoras: copiar `deploy/multinodo/.env.example` como `.env` con las IP reales y ejecutar `maquina-a.yml` en una y `maquina-b.yml` en la otra; luego `deploy/multinodo/iniciar-replica.sh` en la computadora A.
- La configuración de cada API se pasa por variables de entorno: `MONGODB_URI`, `OTEL_EXPORTER_OTLP_ENDPOINT`, `OTEL_RESOURCE_ATTRIBUTES` (nombre de la instancia).

### Validación (pruebas realizadas)
- Nginx reparte el tráfico por igual entre `metadata-api-1` y `metadata-api-2`.
- Al apagar una instancia, las peticiones siguen respondiendo 200 y todo el tráfico pasa a la otra.
- Al apagar el primario de MongoDB, los otros nodos eligen uno nuevo y el servicio se recupera solo; el nodo caído vuelve como secundario.
- El dashboard de Grafana (sección "Redundancia") muestra cuántas instancias de cada API están activas y cómo se reparte el tráfico.
- Un registro hecho por Nginx llega también a `users-api-2` (`POST /internal/replicate` → 200).
- Con `users-api-1` apagado, el login responde 200 desde la réplica y el registro responde 504 (limitación aceptada).
- Las rutas `/internal/` pedidas desde afuera responden 403.

### Limitaciones conocidas
- Con 2 computadoras, MongoDB tolera la caída de la computadora B (A conserva la mayoría, 2 de 3 nodos), pero no la de A. Tolerar cualquiera de las dos requiere un tercer nodo en una tercera máquina.
- Cada computadora tiene su propio Nginx; si cae la computadora a la que apunta la web, hay que cambiar la web a la otra.
- Mientras el primario de users-api esté caído, el login y las consultas siguen funcionando, pero el registro y los cambios de usuarios no.
