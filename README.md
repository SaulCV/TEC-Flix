# TEC-Flix

Implementación de un servicio tipo streaming utilizando C++, MongoDB y React.

## Frontend

La aplicación web se encuentra en `node/web` y utiliza React, TypeScript y Vite.

```bash
cd node/web
npm install
npm run dev
```

La autenticación actual es mockeada para permitir el desarrollo independiente del backend.

- Correo demo: `demo@tecflix.com`
- Contraseña demo: `TecFlix123!`

Un login exitoso navega al catálogo mock de 20 videos. Permite ordenar por título, autor y fecha de carga, paginar y editar/eliminar metadata de los videos propios durante la sesión. `src/catalogMocks.ts` contiene los datos del catálogo y `src/userMocks.ts` concentra la lógica de autenticación; ambos módulos pueden sustituirse luego por sus APIs.
