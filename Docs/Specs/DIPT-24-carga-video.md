### Fecha: 23/11/26

# DIPT-24 — Endpoint de carga de video con validación de cuota

## 1. Objetivo

Implementar en `cpp/streaming-api/` un endpoint HTTP `POST /users/<user_id>/videos` que reciba un archivo video mediante `multipart/form-data`, valide la cuota de almacenamiento del usuario contra `users-api` y publique el archivo en el almacenamiento propio sin posibilidad de sobrescritura.

El componente seguirá el paradigma de POO, separará la lógica de orquestación de la validación, del cliente de cuota y del almacenamiento, y permitirá probar cada parte de manera independiente mediante GoogleTest.

## 2. Alcance

Esta tarea incluye:

- Endpoint HTTP de carga en streaming-api (servidor Crow).
- Validación de la solicitud (tamaño, identificador de usuario, multipart, extensión).
- Cliente HTTP interno hacia `users-api` para reservar cuota (`PATCH /users/<u>/quota`).
- Política de errores, fallos de red, concurrencia y rollback de cuota, con garantías y limitaciones explícitas.
- Almacenamiento por usuario con identificador de video y publicación exclusiva (sin sobrescritura).
- Configuración mediante variables de entorno.
- Telemetría de operaciones y fallos.
- Pruebas unitarias e de integración en el módulo.

Esta tarea no incluye:

- Transcodificación del archivo subido (DIPT-19 ya la cubre como componente; se invocará en tareas posteriores).
- Creación de metadata en MongoDB.
- Autenticación ni autorización real del usuario.
- Modificar contratos, código o configuración de `users-api`, `metadata-api`, CI o archivos compartidos (`cpp/CMakeLists.txt`, `cpp/vcpkg.json`, `.github/workflows/ci.yml`).
- Idempotencia por `video_id` proporcionado por el cliente (decisión D3, ver §10.1).
- Limpieza periódica de huérfanos por caída del proceso (ver §11).

## 3. Arquitectura

Todo el código vive en `cpp/streaming-api/` y sigue las capas ya establecidas en el repo (controller/servicio/interfaz sustituible, patrón `ITranscoder`/`IProcessRunner`):

```
cpp/streaming-api/
├── include/streaming/
│   ├── QuotaClient.hpp        # IQuotaClient (interfaz pura) + tipos QuotaReservation/QuotaError
│   ├── AsioQuotaClient.hpp    # Implementación con Asio (síncrona, con timeout)
│   ├── UploadValidator.hpp    # Validación de user_id, Content-Length, filename y extensión
│   ├── StagingPublisher.hpp   # Publicación exclusiva extraída de DIPT-19 (ver §8.2)
│   ├── VideoStorage.hpp       # Rutas, identificador de video, staging y publicación
│   ├── UploadService.hpp      # Orquestación: validar → reservar → publicar → confirmar/rollback
│   └── (existentes) ITranscoder.hpp, IProcessRunner.hpp, TranscodeResult.hpp, ...
├── src/
│   ├── AsioQuotaClient.cpp, UploadValidator.cpp, StagingPublisher.cpp,
│   ├── VideoStorage.cpp, UploadService.cpp
│   ├── FFmpegTranscoder.cpp   # Reutiliza StagingPublisher (comportamiento sin cambios)
│   └── main.cpp               # Servidor Crow, rutas y wiring (hoy es un placeholder)
└── tests/                     # GoogleTest con test_main.cpp existente
```

Responsabilidades:

- **`IQuotaClient`**: interfaz pura con un método de reserva (`reserve(user_id, bytes)`). Permite sustituir por un doble falso en pruebas, igual que `ITranscoder`.
- **`AsioQuotaClient`**: implementación síncrona con deadline de conexión/lectura usando Asio (ya presente en el módulo). Sin dependencias nuevas.
- **`UploadValidator`**: reglas de validación puras, sin I/O de red ni de disco.
- **`VideoStorage`**: cálculo de rutas, generación del identificador de video y publicación exclusiva del directorio.
- **`UploadService`**: orquestación y política de rollback; no conoce HTTP ni Asio.
- **`main.cpp`**: rutas Crow, mapeo de errores a códigos HTTP y telemetría.

## 4. Contratos HTTP

### 4.1 Solicitud

```
POST /users/<user_id>/videos
Content-Type: multipart/form-data; boundary=<boundary>
Content-Length: <n>                       # obligatorio (ver §6)

--<boundary>
Content-Disposition: form-data; name="file"; filename="viaje.mp4"
Content-Type: video/mp4

<bytes del archivo>
--<boundary>--
```

Reglas del cuerpo:

- Se requiere **exactamente una** parte llamada `file` con `filename` no vacío. Cero partes o más de una → `400`.
- El `filename` original **no se usa en disco**: solo se extrae la extensión (último punto, en minúsculas) y se valida contra la whitelist.
- El archivo debe tener al menos 1 byte.
- Otros campos de formulario se ignoran.
- No se exige un `Content-Type` concreto de la parte (los navegadores varían); solo el `Content-Type` principal `multipart/form-data`.

### 4.2 Respuesta de éxito

```
201 Created
Content-Type: application/json

{
  "user_id": "juan123",
  "video_id": "3f2a9c7e-8b1d-4a6f-9c2e-7d5a1b0e4f11",
  "bytes": 1048576,
  "filename": "viaje.mp4",
  "storage_path": "juan123/3f2a9c7e-8b1d-4a6f-9c2e-7d5a1b0e4f11/source.mp4"
}
```

- `storage_path` es la ruta **relativa bajo `STREAMING_STORAGE_ROOT`**.
- `bytes` es el tamaño real de la parte `file` (no el `Content-Length`, que incluye los límites del multipart).

### 4.3 Códigos de error

| Condición | Código | Cuerpo JSON |
|-----------|--------|-------------|
| `Content-Length` ausente | **411** | `{"error":"length_required"}` |
| `Content-Length` > límite máximo | **413** | `{"error":"payload_too_large","max_bytes":67108864}` |
| `user_id` inválido | **400** | `{"error":"invalid_user_id"}` |
| multipart inválido (sin parte `file`, vacío, sin filename, duplicado) | **400** | `{"error":"invalid_multipart"}` |
| Extensión fuera de la whitelist | **400** | `{"error":"unsupported_extension"}` |
| Usuario desconocido en users-api (`PATCH` → 404) | **404** | `{"error":"user_not_found"}` |
| Cuota insuficiente (`PATCH` → 403) | **403** | `{"error":"quota_exceeded","required_bytes":N,"available_bytes":M}` |
| users-api inaccesible o `PATCH` con resultado incierto (§7.2) | **503** | `{"error":"quota_service_unavailable"}` |
| El destino ya existe (colisión de `video_id`) | **409** | `{"error":"video_conflict"}` |
| Fallo de E/S tras haber reservado: escritura, verificación o mecanismo exclusivo no disponible (§8.2) | **500** | `{"error":"storage_failure"}` |

- El método equivocado (`GET`, `PUT`, ...) sobre la ruta lo responde Crow con **405** automáticamente (no se implementa manejo propio).
- Los errores de validación temprana (411/413/400) ocurren **antes** de tocar la cuota y **antes** de escribir cualquier archivo.
- El `409` se reserva **exclusivamente** para "el destino ya existe". La indisponibilidad del mecanismo exclusivo y el resto de fallos de E/S de publicación son `500` (§8.2): **ningún fallo de publicación se clasifica como conflicto** y ninguno sobrescribe contenido existente.
- Las respuestas de error siempre incluyen `Content-Type: application/json` (patrón ya usado en users-api).

## 5. Configuración

| Variable de entorno | Valor por defecto | Descripción |
|---------------------|-------------------|-------------|
| `STREAMING_PORT` | `18082` | Puerto del servidor de streaming-api (asignado a este módulo) |
| `STREAMING_STORAGE_ROOT` | `storage` | Raíz del almacenamiento de videos (ruta relativa; sin rutas absolutas de máquina) |
| `USERS_API_BASE_URL` | `http://localhost:18080` | Base de users-api. **Verificado:** users-api escucha en `18080` (`cpp/users-api/src/api/main.cpp`, `app.port(18080)`), sin variable de entorno propia |
| `STREAMING_MAX_VIDEO_BYTES` | `67108864` (64 MiB) | Límite máximo del archivo aceptado (decisión D1) |
| `STREAMING_QUOTA_TIMEOUT_MS` | `5000` | Deadline del cliente de cuota contra users-api |

- `FFMPEG_PATH` (DIPT-19) se mantiene sin cambios.
- No se documentan variables de logging: **no existen en el código actual** y no se inventan en esta tarea.
- Toda configuración llega por variables de entorno o parámetros; sin credenciales ni valores incrustados.

## 6. Validaciones

Orden de evaluación (cada fallo corta antes de producir efectos):

1. **Presencia de `Content-Length`** → si falta: `411`. (Crow no limita el cuerpo; la cabecera es la única palanca temprana, ver §11.)
2. **`Content-Length` ≤ `STREAMING_MAX_VIDEO_BYTES`** → si lo supera: `413`. El `Content-Length` **incluye el overhead del multipart** (boundary, cabeceras de parte y saltos de línea), por lo que se usa como **cota superior conservadora**: rechaza tempranamente cualquier cuerpo que pueda exceder 64 MiB, pero también rechazará un cuerpo cuyo archivo quepa en el límite si su overhead lo hace pasar de 64 MiB. **El límite autoritativo sobre el archivo es la regla 6** (el límite D1 se mide en bytes de archivo, no de cuerpo completo); la regla 2 es solo un filtro temprano. Las pruebas usan tamaños fuera de la zona ambigua (§14, criterio 3).
3. **Formato de `user_id`**: 1–49 caracteres, `[A-Za-z0-9_-]` (mismo criterio de users-api). Crow **no decodifica** parámetros de ruta, así que no se admite `%`, `/` ni espacios → `400`.
4. **Cuerpo multipart**: parte `file` única, `filename` no vacío, archivo ≥ 1 byte → `400`.
5. **Extensión**: extraída del `filename`, en minúsculas, debe pertenecer a la whitelist declarada como constante `kAllowedExtensions = {".mp4", ".webm", ".mov", ".mkv"}` → `400`.
6. **Tamaño real** de la parte `file` ≤ `STREAMING_MAX_VIDEO_BYTES` → `413`. Esta es la comprobación **autoritativa** del límite D1: valida el archivo ya parseado con independencia de lo que declare la cabecera (defensa ante `Content-Length` inexacto o engañoso).

Ninguna de estas validaciones escribe archivos ni consume cuota.

## 7. Política de errores, red, concurrencia y rollback

### 7.1 Flujo de una carga válida

```
1. Validaciones §6 (sin efectos secundarios)
2. PATCH /users/<user_id>/quota  {"delta_bytes": +size}    ← RESERVA
   ├─ 404 → 404 user_not_found          (respuesta confirmada: sin reserva)
   ├─ 403 → 403 quota_exceeded          (respuesta confirmada: sin reserva)
   ├─ fallo de conexión antes de enviar → 503   (confirmado: sin reserva, §7.2)
   └─ timeout / corte tras enviar / respuesta ilegible → 503   (resultado INCIERTO:
      sin escritura, reserva por confirmar, §7.2)
3. Escribir el archivo en un directorio staging hermano del destino (único, con nombre no colisionable)
4. Verificar que el archivo quedó completo (tamaño leído == size)
5. Publicación exclusiva del directorio staging → <root>/<user>/<video_id>/   (§8.2)
   ├─ éxito → 201 con JSON
   ├─ destino ya existe (colisión) → rollback (7.5) → 409 video_conflict
   └─ fallo de E/S o mecanismo exclusivo no disponible → rollback (7.5) → 500 storage_failure
```

La reserva **siempre** precede a cualquier escritura: ningún fallo de cuota deja archivos. En los casos de resultado **incierto** del `PATCH` (§7.2) se garantiza únicamente que no se escribe ningún archivo; el estado de la cuota queda por confirmar.

### 7.2 Fallos de red y respuestas perdidas

Se distinguen dos clases de fallo, con garantías diferentes:

**Clase A — fallo de conexión confirmado (la solicitud nunca llegó a enviarse por completo):** rechazo de conexión, fallo de resolución DNS, imposibilidad de establecer el socket. users-api nunca recibió el `PATCH` → **se garantiza que no hay reserva**; se responde `503` y no se escribe nada.

**Clase B — operación `PATCH` con resultado incierto (la solicitud se envió y la respuesta no llegó a confirmarse):** timeout esperando la respuesta, corte de conexión tras enviar, respuesta truncada o JSON ilegible. **No es posible saber si users-api aplicó el `delta_bytes`.** Se responde `503`; se garantiza que **no se escribe ningún archivo** (la escritura es posterior a la respuesta), pero **la cuota puede o no haber quedado reservada**: no se afirma ausencia de reserva ni reversión en ninguna dirección. Una reserva aplicada sin archivo queda como fuga documentada (§7.4, §11).

| Situación | Clase | Comportamiento |
|-----------|-------|----------------|
| Conexión rechazada / DNS inválido (antes de enviar) | A | `503`, **sin reserva** confirmada, sin escritura |
| Timeout de `STREAMING_QUOTA_TIMEOUT_MS` esperando respuesta | B | `503`, sin escritura, reserva **incierta** |
| Corte de conexión tras enviar la solicitud | B | `503`, sin escritura, reserva **incierta** |
| Respuesta truncada / JSON ilegible | B | `503`, sin escritura, estado de cuota **incierto** (p. ej. un `200` truncado) |
| Respuesta completa `200` | — | Reserva **confirmada** y aplicada |
| Respuesta completa `403` o `404` | — | Reserva **confirmada como no aplicada** (users-api no incrementa la cuota en estos casos) |
| La reserva se aplicó pero su respuesta se perdió | B | `503` al cliente, **cuota reservada sin archivo** (fuga; sin reconciliación en esta tarea) |
| La respuesta `201` se pierde tras publicar | — | El cliente puede reintentar: **se duplicará el cargo de cuota** (decisión D3; ver §11) |
| El cliente se desconecta durante la subida | — | Crow corta la conexión por inactividad (5 s sin datos); el handler no llega a ejecutar la reserva |

### 7.3 Concurrencia

- `users-api` procesa cada `PATCH` de forma atómica por petición (B-tree con `shared_mutex` y `flush`, proceso único): dos reservas concurrentes del mismo usuario se serializan correctamente.
- **No hay carrera de admisión (TOCTOU):** no se consulta `GET .../quota` antes de aceptar; la propia reserva (`PATCH` con `delta_bytes`) es el mecanismo de admisión. Si no alcanza, users-api responde `403` (confirmado, sin reserva) y no se escribe nada.
- Las cargas concurrentes de distintos usuarios no comparten estado: cada una opera su directorio `<user>/<video_id>/`.
- El streaming-api sí sirve peticiones en varios hilos (`multithreaded`): `UploadService` no comparte estado mutable sin proteger; el identificador de video es único por generación.

### 7.4 Lo que NO se promete (sin atomicidad entre servicios)

1. **No existe transacción entre users-api y el disco.** Un fallo o caída del proceso entre el paso 2 y el paso 5 deja la cuota reservada sin archivo correspondiente; lo mismo aplica a los casos de resultado incierto del §7.2.
2. **No hay bloqueo distribuido.** Dos procesos de streaming-api apuntando al mismo `STREAMING_STORAGE_ROOT` se coordinan únicamente por la publicación exclusiva del directorio (§8.2), no por la cuota.
3. **No hay reconciliación ni sanación automática** de cuotas huérfanas ni de archivos huérfanos en esta tarea.
4. El éxito del `201` garantiza: cuota reservada **y** archivo publicado íntegro. Nada más allá de ese contrato.

### 7.5 Rollback de cuota (compensación)

Si la reserva (paso 2) se **confirmó** con `200` y cualquier paso posterior falla, se ejecuta en el mismo hilo:

```
PATCH /users/<user_id>/quota  {"delta_bytes": -size}     ← compensación
borrar staging (guardián RAII)
mapear el fallo original a 409/500
```

La compensación tiene **dos resultados posibles, que se distinguen explícitamente**:

- **Compensación confirmada:** users-api responde `200` al `delta_bytes` negativo → la cuota queda liberada y el valor previo queda restablecido (verificable en pruebas con el doble falso de `IQuotaClient`).
- **Compensación no confirmada:** timeout, corte, `404` o respuesta ilegible → **no se afirma, no se garantiza ni se promete** que la cuota haya sido liberada; puede seguir reservada. Se registra `log ERROR` y el contador de telemetría `streaming.quota_rollback_failures`, y se responde igualmente el fallo original (`409`/`500`): el cuerpo de la respuesta **no declara reversión** porque no hay forma de confirmarla. Esta situación queda como limitación documentada (§11.6).

En ningún caso el rollback borra archivos preexistentes ajenos a la operación: solo el staging propio (guardián RAII, patrón de DIPT-19).

## 8. Almacenamiento e identificadores

### 8.1 Esquema

```
<STREAMING_STORAGE_ROOT>/
└── <user_id>/
    └── <video_id>/
        └── source<ext>          # ext = extensión validada, en minúsculas
```

- **`user_id`**: tal cual llega en la ruta (validado, 1–49 chars `[A-Za-z0-9_-]`), sin decodificar.
- **`video_id`**: UUIDv4 generado en el servidor con `std::random_device`/`std::mt19937` (patrón ya usado en `MediaProbe`; sin dependencias nuevas). No se acepta del cliente (decisión D3).
- **Nombre en disco `source<ext>`**: estable y predecible para futuros consumidores (metadata/transcodificación); el `filename` original solo viaja en la respuesta JSON.
- Los directorios de usuario se crean bajo demanda.

### 8.2 Publicación exclusiva (reutiliza la estrategia aprobada de DIPT-19)

Se reutiliza literalmente la estrategia implementada en `FFmpegTranscoder.cpp` (sección "Estrategia aprobada"):

1. El staging es **hermano del destino** (mismo volumen) con nombre único (timestamp + intento, límite de 8 intentos).
2. **Destino existente / colisión de `video_id`:** si el destino ya existe (aunque esté vacío), la operación falla **sin sobrescribir nada** y se responde `409 video_conflict`. Como el `video_id` lo genera el servidor, la colisión es improbable, pero se trata explícitamente: **no se reintenta la generación ni se pisa el contenido existente** en esta tarea.
3. Un **único movimiento exclusivo y atómico** del directorio staging íntegro hacia el destino:
   - Windows: `MoveFileExW` con `dwFlags = 0`.
   - Linux: `renameat2()` con `RENAME_NOREPLACE`.
   - **Mecanismo exclusivo no disponible** (kernel sin `renameat2`/`RENAME_NOREPLACE`, o fallo distinto de "ya existe"): **no se recurre a `rename()` a ciego**, no se sobrescribe nada y se responde **`500 storage_failure`**. Esta condición **no** es un conflicto: el `409` queda reservado únicamente para "el destino ya existe" (§4.3).
4. Tras el movimiento exitoso se libera el guardián RAII (la ruta del staging ya no pertenece a la operación); ante cualquier fallo, el guardián retira únicamente los temporales de esta operación.

**Ningún caso de esta sección sobrescribe archivos existentes**; el contenido preexistente queda intacto sea cual sea el desenlace.

Para reutilizarla sin duplicar código, los helpers internos de DIPT-19 (`createStagingDirectory`, `publishStaging`, guardián de staging) se **extraen a un componente interno compartido** `StagingPublisher` dentro de `cpp/streaming-api/`, consumido tanto por `FFmpegTranscoder` como por `VideoStorage`. Es un refactor de comportamiento idéntico: **las pruebas existentes de DIPT-19 deben seguir verdes** y `FFmpegTranscoder` no cambia su contrato público.

## 9. Seguridad — limitaciones de la identificación temporal

El usuario se identifica únicamente por el `user_id` de la ruta. Limitaciones conocidas y aceptadas para esta tarea:

1. **No hay autenticación:** cualquier cliente puede afirmar ser cualquier usuario.
2. **No hay autorización:** solo se valida el formato del identificador, no la pertenencia.
3. **Cuota disputable:** un tercero puede agotar el presupuesto de storage de otra víctima (denial of service sobre la cuota).
4. **Identificador en claro** en la URL (queda en logs de proxies y servidores).
5. **Adecuado solo para laboratorio y E2E.** Camino futuro fuera de alcance: middleware de auth en Crow (`CROW_MIDDLEWARES` ya soportado) o token firmado ligado al `user_id`.

## 10. Decisiones técnicas

### 10.1 Decisiones aprobadas

| # | Decisión | Valor/estado |
|---|----------|--------------|
| **D1** | Límite máximo de carga inicial | **64 MiB** (`STREAMING_MAX_VIDEO_BYTES`, configurable). Medido en bytes de archivo (regla 6 de §6); el `Content-Length` se usa solo como filtro temprano conservador (regla 2 de §6) |
| **D2** | Código de cuota insuficiente | **403**, consistente con el `403 "Storage quota exceeded"` de users-api |
| **D3** | Idempotencia por `video_id` del cliente | **No se implementa.** El riesgo de reintentos que duplican cuota queda documentado en §7.2 y §11 |
| **D4** | Buffering de Crow | Permitido **solo en desarrollo controlado** con las limitaciones documentadas (§11). Para despliegue se **exige** una protección que limite el cuerpo **antes** de que llegue a Crow (reverse proxy con límite de tamaño) |

Decisiones de ingeniería (sin intervención humana pendiente):

- Cliente de cuota **síncrono con deadline** en Asio: los handlers de Crow corren en su thread pool, la llamada es corta y lo sincrónico es testeable sin estado asíncrono.
- **Sin dependencias nuevas:** `vcpkg.json` sin cambios; Crow vía `FetchContent` con el nombre `crow` (mismo nombre que users-api → no se crea una tercera copia de Crow); Asio ya presente en el módulo.
- JSON con `crow::json` (patrón de users-api); pruebas con GoogleTest y `test_main.cpp` existentes; UUID con `<random>` (patrón de `MediaProbe`); telemetría con `telemetry.h` y el middleware de métricas existentes.
- Reserva **antes** de escribir (evita archivos huérfanos por fallo de cuota) con rollback compensatorio cuyo resultado se clasifica como confirmado o no confirmado (§7.5).

### 10.2 Criterio de consistencia tecnológica (obligatorio)

> Toda propuesta de tecnología o patrón para DIPT-24 debe priorizar lo ya usado en Tecflix. Antes de introducir algo nuevo se examinarán las soluciones reutilizables del repo (Crow, Asio, CMake/FetchContent, GoogleTest, patrones interfaz/implementación y capas controller-servicio-repositorio, middleware de telemetría). Si lo existente no cubre la necesidad, se justificará técnicamente y se detallará su impacto en dependencias y módulos compartidos.

| Necesidad | Reutilización en Tecflix |
|-----------|--------------------------|
| Servidor HTTP y rutas | Crow (mismo `FetchContent`, nombre `crow`) |
| Cliente HTTP hacia users-api | Asio (ya en el árbol del módulo) |
| JSON | `crow::json` |
| Publicación sin sobrescritura | Estrategia exclusiva de DIPT-19 (§8.2) |
| Interfaz sustituible para pruebas | Patrón `ITranscoder`/`IProcessRunner` → `IQuotaClient` |
| Pruebas | GoogleTest + `test_main.cpp` existente |
| UUID | `<random>` (patrón de `MediaProbe`) |
| Telemetría | `telemetry.h` + middleware existente |
| Dependencias nuevas | **Ninguna** |

## 11. Limitaciones

1. **Crow v1.2.0 no tiene `body_limit` ni streaming de peticiones:** `req.body` se acumula completo en memoria antes de que corra el handler. Nuestro límite (413 por `Content-Length`) actúa **después** del buffering. Con un `Content-Length` mentiroso o transferencia chunked maliciosa, el proceso puede crecer en memoria sin límite. **D4:** aceptado solo en desarrollo controlado; **en despliegue es obligatorio** un reverse proxy que rechace cuerpos grandes antes de Crow.
2. **Memoria pico ≈ 2× el tamaño del archivo** (copia del parser + escritura), por el diseño de Crow. Con el límite de 64 MiB, ~128 MiB por carga concurrente.
3. **Timeout de inactividad de 5 s** en Crow (se reinicia con cada chunk de 4096 B): una subida que entregue menos de ~4096 B cada 5 s será cortada.
4. **Sin atomicidad entre servicios** (§7.2 clase B, §7.4): caída o respuesta perdida entre reserva y publicación = cuota reservada sin archivo.
5. **Respuesta 201 perdida → reintento duplica cuota** (D3, §7.2). Sin idempotencia en esta tarea.
6. **Compensación de cuota no confirmada → `used_bytes` puede quedar inflado** hasta una reconciliación futura (§7.5). No se garantiza reversión cuando el resultado de la compensación no pudo confirmarse.
7. **Caída del proceso deja staging residual** (el guardián RAII solo actúa en rutas normales); la limpieza periódica está fuera de alcance.
8. **Solo se valida la extensión**, no el contenido real del archivo (no se ejecuta FFmpeg sobre él en esta tarea).
9. **La CI no ejecuta `ctest`:** las pruebas corren solo en local (situación existente; no se modifica CI).

## 12. Restricciones del repositorio y convenciones

- El desarrollo se realiza en la rama `feature/DIPT-24`.
- Las modificaciones se limitan a `cpp/streaming-api/` y `Docs/Specs/DIPT-24-carga-video.md`.
- **No se modifica** `cpp/CMakeLists.txt`, `cpp/vcpkg.json`, la CI, ni contratos/código de `users-api` y `metadata-api` (módulos de otros desarrolladores).
- La configuración de C++20 y de los targets del módulo se hace exclusivamente en `cpp/streaming-api/CMakeLists.txt`.
- Cualquier cambio necesario en archivos compartidos deberá comunicarse y acordarse previamente con el equipo.
- C++20, POO, nombres en inglés, documentación Doxygen **en español**, sin código duplicado, sin números mágicos ni variables globales.
- Los agentes deberán consultar `SPEC.md` y esta especificación antes de implementar, explicar los cambios propuestos y contar con autorización del desarrollador antes de modificar archivos.

## 13. Bloques de implementación

Cada bloque es autónomo, mergeable y verificable por separado. Los bloques solo tocan `cpp/streaming-api/` (esta especificación, en `Docs/Specs/`, ya fue creada y aprobada).

| Bloque | Contenido | Pruebas asociadas (GoogleTest, locales) |
|--------|-----------|------------------------------------------|
| **B1** | Configuración por env + esqueleto de ruta `POST /users/<string>/videos` en `main.cpp` + `UploadValidator` | Tabla de validación: `user_id` válidos/inválidos (1, 49, 50, `%`, `/`, espacio), extensiones dentro/fuera de whitelist, 411/413 con `Content-Length` ausente o excedido, y límite D1 aplicado al tamaño real de archivo (regla 6 de §6) |
| **B2** | Extracción de `StagingPublisher` desde DIPT-19 (refactor sin cambio de comportamiento) + `VideoStorage` (UUID, rutas, staging, publicación exclusiva) | Creación de UUID/rutas; publicación exclusiva en directorio temporal aislado (patrón `buildTempDir` de DIPT-19); **fallo si el destino ya existe** (colisión → `409`, contenido existente intacto); mecanismo exclusivo no disponible → **`500`, no `409`**, sin sobrescritura; limpieza del staging en fallo; **pruebas existentes de DIPT-19 siguen verdes** |
| **B3** | `IQuotaClient` + `AsioQuotaClient` (timeout, parseo de 200/403/404/no-JSON) | Servidor falso de users-api en puerto efímero (Crow en el propio test): 200, 403, 404, timeout, conexión rechazada (clase A), corte tras enviar y cuerpo ilegible (clase B), sin respuesta |
| **B4** | `UploadService`: orquestación completa + rollback compensatorio con resultado confirmado/no confirmado | Doble falso de `IQuotaClient` + storage temporal: inyección de fallo en cada paso (403, 404, timeout antes/después de enviar, escritura fallida, verificación fallida, publicación en destino existente, mecanismo exclusivo no disponible). Por cada escenario se comprueba: **(a) compensación confirmada** → cuota restaurada al valor inicial, sin archivos ni residuos; **(b) compensación no confirmada** → `409`/`500` al cliente, sin archivos ni residuos, contador `streaming.quota_rollback_failures` incrementado y **sin asumir** cuota restaurada (el doble falso registra la intención de compensación enviada) |
| **B5** | Wiring completo en `main.cpp` (servidor Crow, puerto configurable), `CMakeLists.txt` del módulo, telemetría de contadores | Integración: servidor real en puerto efímero + users-api falso. Escenario exitoso: **comparación byte a byte** del archivo almacenado con el binario enviado, cuota **antes/después** (inicial → inicial + size), estructura `<root>/<user>/<video_id>/source<ext>` exacta. Escenarios de error (400/411/413/404/403/503/409/500): cuota sin cambios o con el estado documentado en §7.2/§7.5, **ausencia total de residuos** (ni staging ni directorios parciales) y contenido preexistente intacto en `409`. Concurrencia: N cargas simultáneas con cuota final igual a la suma de los tamaños |
| **B6** | Documentación: esta especificación, Doxygen en español de las clases nuevas y README de streaming-api. **Nada más:** cualquier cambio en `SPEC.md` u otros archivos compartidos queda fuera de este bloque y requiere autorización expresa previa del equipo | Revisión humana; `ctest` del módulo en verde |

Verificación local obligatoria en cada bloque: `cmake --build` + `ctest` de `cpp/streaming-api/` (la CI no los ejecuta).

## 14. Criterios de aceptación

La tarea DIPT-24 se considerará completada cuando se cumplan estas condiciones, verificables de forma independiente:

1. El módulo compila con C++20 y CMake **sin modificar** `cpp/CMakeLists.txt`, `cpp/vcpkg.json`, CI ni otros módulos.
2. `POST /users/<user_id>/videos` con multipart válido y cuota disponible responde `201` con el JSON de §4.2, la cuota aumenta exactamente `bytes`, y el archivo existe en `<root>/<user_id>/<video_id>/source<ext>` con **contenido byte a byte idéntico** al enviado y tamaño exacto.
3. `Content-Length` ausente → `411`; `Content-Length` > 64 MiB (que incluye el overhead del multipart) → `413`; ambos sin escritura ni reserva. Las pruebas usan tamaños fuera de la zona ambigua: archivo claramente menor que 64 MiB → aceptado; archivo de más de 64 MiB → `413` temprano; y el límite sobre el tamaño real del archivo (regla 6 de §6) se prueba por unidad con un valor claramente excedido.
4. `user_id` fuera de la gramática (vacío, >49 chars, con `/`, `%` o espacio) → `400`.
5. Sin parte `file`, archivo vacío o extensión fuera de whitelist → `400`, sin escritura ni reserva.
6. Usuario inexistente → `404`.
7. Cuota insuficiente → `403` (consistente con users-api) y **ningún archivo creado**.
8. users-api inaccesible antes de enviar → `503` con reserva **descartada** (clase A); timeout o corte tras enviar → `503` con reserva **clasificada como incierta** (clase B, §7.2). En ambos casos: **ningún archivo creado** y ninguna afirmación de reversión.
9. Fallo de escritura tras reservar → `500` con staging limpiado. Si la compensación se **confirma** (`200`) → cuota restaurada al valor previo; si **no se confirma** → contador `streaming.quota_rollback_failures` incrementado, sin archivos ni residuos y **sin afirmar** reversión de cuota (§7.5). Ambos escenarios deben estar cubiertos por pruebas con doble falso de `IQuotaClient`.
10. Si el destino ya existe → `409` con el contenido existente **intacto**; si el mecanismo exclusivo no está disponible → `500` (no `409`) y también sin sobrescritura (publicación exclusiva de DIPT-19 reutilizada, §8.2).
11. N cargas concurrentes para el mismo usuario dejan la cuota consumida igual a la **suma** de los tamaños publicados, sin carrera.
12. `ctest` de `cpp/streaming-api` en verde, **incluidas las pruebas existentes de DIPT-19** tras la extracción de `StagingPublisher`.
13. Las limitaciones de §7 y §11 (resultado incierto del `PATCH`, compensación no confirmada, sin atomicidad entre servicios, reintentos, buffering de Crow, seguridad de la identificación temporal) están documentadas en el código (Doxygen en español) y en esta especificación; no se prometen garantías inexistentes.
14. La implementación cumple `SPEC.md`: C++20, POO, separación de responsabilidades, telemetría y convenciones del repo.
