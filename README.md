# TEC-Flix

Implementación de un servicio tipo streaming utilizando C++, MongoDB y React.

## Frontend

La aplicación web se encuentra en `node/web` y utiliza React, TypeScript y Vite.

```bash
cd node/web
npm install
npm run dev
```

La web se conecta a la API de usuarios (`http://localhost:18080`) y a la API de metadata (`http://localhost:18081`). Se pueden cambiar las direcciones con `VITE_USERS_API_URL` y `VITE_METADATA_API_URL` en un archivo `.env.local` dentro de `node/web`. El login y el registro usan nombre de usuario y contraseña; el catálogo carga, ordena y pagina los videos desde la API de metadata.

El reproductor Shaka usa `url_stream` de la metadata cuando está disponible. Si falta, utiliza el flujo público de prueba MPEG-DASH. Puedes reemplazarlo definiendo `VITE_DEMO_STREAM_URL` en `node/web/.env.local`; por defecto se usa `https://storage.googleapis.com/shaka-demo-assets/angel-one/dash.mpd`.

El catálogo también envía a la API los cambios y eliminaciones de metadata de los videos propios. Para usar la aplicación, levanta ambos servicios REST junto con MongoDB antes de iniciar la web.
