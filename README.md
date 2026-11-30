# TEC-Flix

Implementación de un servicio tipo streaming utilizando C++, MongoDB y React.

## Frontend

La aplicación web se encuentra en `node/web` y utiliza React, TypeScript y Vite.

```bash
cd node/web
npm install
npm run dev
```

La web se conecta a las API de usuarios (`http://localhost:18080`), metadata (`http://localhost:18081`) y streaming (`http://localhost:18082`). Se pueden cambiar las direcciones con `VITE_USERS_API_URL`, `VITE_METADATA_API_URL` y `VITE_STREAMING_API_URL` en un archivo `.env.local` dentro de `node/web`. El login y el registro usan nombre de usuario y contraseña; el catálogo carga, ordena y pagina los videos desde la API de metadata.

El formulario «Subir video» envía el archivo como `multipart/form-data` a Streaming y registra la metadata en la API correspondiente. Admite `.mp4`, `.webm`, `.mov` y `.mkv`; el límite predeterminado del backend es 64 MiB (`STREAMING_MAX_VIDEO_BYTES`).

Shaka reproduce la URL `url_stream` guardada en metadata. Las cargas del endpoint DIPT-24 guardan el original, pero no ejecutan FFmpeg ni publican archivos DASH. Para reproducir una carga, primero deben existir `manifest.mpd` y sus segmentos en `<STREAMING_STORAGE_ROOT>/<user_id>/<video_id>/dash/`; el servicio los entrega en `/users/<user_id>/videos/<video_id>/dash/<filename>`. La web no usa un flujo demo como fallback y mostrará el error de Streaming si los artefactos todavía no están publicados. Si falla la creación de metadata después de cargar el original, la web informa que el archivo quedó almacenado y no pudo confirmarse su ficha.

El catálogo también envía a la API los cambios y eliminaciones de metadata de los videos propios. Para usar todas las funciones, levanta las API de usuarios, metadata y streaming, además de MongoDB, antes de iniciar la web.
