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
- C++20 + CMake
- Node.js 24, React + TypeScript
- MongoDB
- FFmpeg
- Shaka Player o Dash.js (por definir)
- OpenTelemetry + Prometheus/Grafana o Aspire (por definir)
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
- /observability      → dashboard de telemetría (Aspire) con Docker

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
| Campo de correo | login-email |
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

Los nombres siguen las convenciones semánticas de OpenTelemetry.