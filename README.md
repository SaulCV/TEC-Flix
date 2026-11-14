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

Un login exitoso navega al catálogo placeholder. El módulo `src/userMocks.ts` concentra la lógica que luego puede sustituirse por la API de usuarios.
