# Streaming API: carga de video (DIPT-24)

Este módulo recibe videos, reserva el espacio del usuario mediante `users-api`
y publica el archivo en el almacenamiento local. La ruta es
`POST /users/<user_id>/videos` con `multipart/form-data`: debe incluir una sola
parte `file`, con `filename` y contenido no vacío. Se admiten `.mp4`, `.webm`,
`.mov` y `.mkv`; la extensión no valida el contenido real del video.

## Configuración

| Variable | Predeterminado | Uso |
| --- | --- | --- |
| `STREAMING_PORT` | `18082` | Puerto HTTP de Crow. |
| `STREAMING_STORAGE_ROOT` | `storage` | Raíz de los archivos publicados. |
| `USERS_API_BASE_URL` | `http://localhost:18080` | Base HTTP de `users-api`. |
| `STREAMING_MAX_VIDEO_BYTES` | `67108864` | Máximo de bytes del archivo (64 MiB). |
| `STREAMING_QUOTA_TIMEOUT_MS` | `5000` | Deadline total de cada llamada de cuota. |

Los valores numéricos inválidos conservan el valor predeterminado. La URL de
`users-api` debe usar `http://`; este cliente no implementa TLS.

## Flujo de carga y cuota

1. `UploadService` valida la longitud declarada, el usuario, el multipart, el
   nombre/extensión y el tamaño real antes de contactar el servicio de usuarios.
2. `AsioQuotaClient` envía `PATCH /users/<user_id>/quota` con un
   `delta_bytes` positivo. Solo una respuesta HTTP `200` completa cuyo cuerpo
   sea un objeto JSON válido y legible confirma la reserva; respuestas
   completas `403` y `404` confirman que no se aplicó.
3. Un fallo antes de enviar completamente la solicitud se clasifica como
   conexión fallida y no deja reserva. Si la solicitud se envió pero no se pudo
   confirmar la respuesta, el resultado es **incierto**: puede haber reserva.
   Esto incluye respuestas `200` incompletas, truncadas o con JSON inválido.
   En ambos casos la carga termina sin escribir archivos.
4. Después de una reserva confirmada, el archivo se escribe y verifica en un
   directorio staging hermano del destino. Si falla el almacenamiento, se
   solicita un delta negativo. Solo una respuesta HTTP `200` completa cuyo
   cuerpo sea un objeto JSON válido y legible confirma la compensación; un
   `200` incompleto, truncado o con JSON inválido deja el resultado incierto.
   Si no se confirma, la cuota puede seguir reservada y la respuesta conserva
   el error original (`409` o `500`). No existe una transacción entre servicios.

La respuesta de éxito es `201`; los errores principales son `400` para entrada
inválida, `411` si falta `Content-Length`, `413` si se excede el límite, `403`
por cuota insuficiente, `404` para usuario inexistente y `503` para fallos de
cuota. `409` se reserva para un destino ya existente; otros fallos de
publicación son `500`.

## Almacenamiento, publicación y concurrencia

Los archivos quedan en
`<root>/<user_id>/<video_id>/source<ext>`. El `video_id` es un UUID generado por
el servidor. Se escribe primero en staging y luego se publica el directorio
completo con una operación exclusiva: `MoveFileExW` sin reemplazo en Windows o
`renameat2(RENAME_NOREPLACE)` en Linux. Si el mecanismo exclusivo no está
disponible, la publicación falla; nunca se usa un reemplazo inseguro.

`StagingDirectoryGuard` retira el staging propio al salir por una ruta normal
de fallo y se libera cuando el movimiento publica el directorio. No puede
limpiar tras una caída abrupta del proceso. `UploadService` no guarda estado
mutable por petición; Crow atiende varias solicitudes y la exclusión del
movimiento evita sobrescrituras entre publicaciones. No hay bloqueo distribuido
ni reconciliación automática de cuota o archivos huérfanos.

## Límites operativos

Crow acumula `req.body` completo antes de ejecutar el handler. Por eso la
validación de `Content-Length` ocurre después del buffering y no limita por sí
sola la memoria consumida por una petición grande. El endpoint solo debe usarse
en desarrollo controlado mientras no haya una protección previa; en despliegue
es obligatorio un proxy inverso que rechace cuerpos grandes antes de enviarlos
a Crow. El límite del archivo se comprueba además sobre los bytes parseados.

La carga identifica al usuario por el `user_id` de la ruta, pero esta tarea no
implementa autenticación ni autorización real.

## Entrega de MPEG-DASH (DIPT-27)

El endpoint `GET /users/<user_id>/videos/<video_id>/dash/<filename>` sirve
`manifest.mpd` (`application/dash+xml`) y los segmentos permitidos
`init-stream<N>.m4s` / `chunk-stream<N>-<N>.m4s` (`video/iso.segment`) desde
`<STREAMING_STORAGE_ROOT>/<user_id>/<video_id>/dash/`. La raíz debe contener
artefactos DASH publicados previamente. DIPT-24 solo almacena `source<ext>` y
no invoca FFmpeg; la publicación de la salida de DIPT-19 en `dash/`, Metadata
y la integración del reproductor web siguen pendientes.

Los parámetros se validan antes de componer la ruta; el archivo se canonicaliza,
se comprueba que quede bajo el directorio DASH y que sea regular, y se hace un
preflight de apertura antes de preparar la respuesta. Crow sirve el archivo
desde disco mediante su respuesta estática (bloques de 16 KiB, `Content-Length`
obtenido por Crow) sin almacenar el segmento entero en memoria de aplicación.
La respuesta cubre el caso de apertura previa; un fallo de lectura posterior
al inicio de la transferencia puede cortar la conexión y no se puede convertir
en JSON 500. Este control tampoco elimina carreras TOCTOU frente a cambios
locales concurrentes del almacenamiento.

Errores controlados: `400 invalid_resource`, `404 resource_not_found` y
`500 resource_unavailable`, siempre sin rutas físicas. No se implementan
autenticación, autorización, `HEAD`, `Range` ni transcodificación automática.
Conocer los identificadores no equivale a tener permiso para reproducir.
