
# DIPT-27 — Endpoint C++ de streaming de segmentos MPEG-DASH

## 1. Objetivo

Implementar en `cpp/streaming-api/` un endpoint HTTP en C++20 que permita distribuir los manifiestos y segmentos MPEG-DASH generados previamente por FFmpeg, para que un reproductor compatible pueda solicitarlos y recibirlos de forma correcta y eficiente.

El componente utilizará el servidor Crow existente y atenderá cada solicitud de manifiesto o segmento de manera independiente. El reproductor determinará el orden de descarga a partir del manifiesto; no se implementará una conexión que envíe todos los segmentos sin solicitudes individuales.

La implementación deberá seguir el paradigma de POO, separar la validación y el acceso al almacenamiento del controlador HTTP y permitir realizar pruebas independientes mediante GoogleTest.

## 2. Alcance

Esta tarea incluye:

- Registrar un endpoint HTTP de lectura para los recursos MPEG-DASH de un video.
- Localizar y entregar un manifiesto `manifest.mpd` y sus segmentos multimedia publicados previamente.
- Mantener URLs compatibles con las referencias relativas que genera FFmpeg en el manifiesto.
- Validar identificadores, nombres de recursos y rutas del sistema de archivos.
- Devolver códigos HTTP, tipos MIME y contenido binario correctos.
- Evitar cargar en memoria el contenido completo de cada segmento por solicitud.
- Reutilizar la configuración, telemetría y tecnologías existentes de Streaming Core.
- Incorporar pruebas unitarias, de integración HTTP y de regresión.

Esta tarea no incluye:

- Ejecutar FFmpeg ni transcodificar archivos como parte de una solicitud de reproducción.
- Conectar automáticamente la carga de DIPT-24 con la transcodificación de DIPT-19.
- Crear o modificar registros de Metadata ni resolver identificadores del catálogo.
- Implementar el reproductor web, autenticación, autorización o enlaces firmados.
- Implementar HLS, WebSocket, CDN ni un mecanismo propio de transmisión continua.
- Reescribir manifiestos MPEG-DASH o introducir nuevas bibliotecas de reproducción.

Las integraciones de carga, transcodificación, Metadata y frontend se consideran responsabilidades separadas. Que una carga haya sido exitosa en DIPT-24 no garantiza que sus artefactos DASH ya existan.

## 3. Entradas y salidas

### 3.1. Entradas

El servidor recibirá solicitudes HTTP con los siguientes componentes:

- `user_id`: identificador del usuario propietario del almacenamiento.
- `video_id`: UUID v4 del video generado en DIPT-24.
- `filename`: nombre de un recurso MPEG-DASH permitido.

Contrato propuesto para esta tarea:

```http
GET /users/<user_id>/videos/<video_id>/dash/<filename>
```

Ejemplos:

```http
GET /users/dipt24test/videos/62a1d205-72ce-4082-bd6e-c65af4047450/dash/manifest.mpd
GET /users/dipt24test/videos/62a1d205-72ce-4082-bd6e-c65af4047450/dash/init-stream0.m4s
GET /users/dipt24test/videos/62a1d205-72ce-4082-bd6e-c65af4047450/dash/chunk-stream0-00001.m4s
```

Esta ruta es una decisión técnica de DIPT-27, no un endpoint previamente definido por Jira. Usa el mismo `user_id`, `video_id` y `STREAMING_STORAGE_ROOT` de DIPT-24.

### 3.2. Salidas

Ante una solicitud válida de un recurso existente, el servidor deberá responder:

- `200 OK`.
- `application/dash+xml` para `manifest.mpd`.
- `video/iso.segment` para archivos `.m4s`.
- Cuerpo con los bytes originales del recurso, sin transformación ni codificación en JSON.
- Longitud de contenido correcta cuando el mecanismo de servicio de archivos de Crow la proporcione.

El archivo original `source<ext>` de DIPT-24 no se expondrá mediante esta ruta.

### 3.3. Organización del almacenamiento

Estructura propuesta para los artefactos MPEG-DASH publicados:

```text
<STREAMING_STORAGE_ROOT>/
└── <user_id>/
    └── <video_id>/
        ├── source<ext>                 # Original almacenado por DIPT-24
        └── dash/
            ├── manifest.mpd
            ├── init-stream0.m4s
            ├── chunk-stream0-00001.m4s
            └── chunk-stream0-00002.m4s
```

DIPT-19 genera el manifiesto y los segmentos en el directorio de salida que recibe el transcodificador; todavía no existe una integración que los publique automáticamente en `dash/`.

La ubicación anterior constituye el contrato de lectura propuesto para DIPT-27 y deberá coordinarse con la tarea que publique esos archivos.

### 3.4. Resultado de la operación

Cada solicitud deberá permitir identificar el resultado mediante el código HTTP.

Las respuestas exitosas entregarán archivos; los errores controlados devolverán JSON con una clave `error` y sin revelar rutas físicas del servidor.

## 4. Reglas de funcionamiento

1. El endpoint atenderá solicitudes `GET` individuales para el manifiesto y los segmentos, sin ejecutar FFmpeg.

2. Se utilizará la raíz de almacenamiento configurada por `STREAMING_STORAGE_ROOT`; no se creará una segunda raíz independiente.

3. `user_id` deberá contener entre 1 y 49 caracteres ASCII del conjunto `[A-Za-z0-9_-]`, siguiendo la convención de DIPT-24.

4. `video_id` deberá respetar el formato canónico de UUID v4 con guiones, coherente con el generador utilizado por `VideoStorage`.

5. `filename` deberá ser exactamente `manifest.mpd` o corresponder a los nombres simples de segmentos de inicialización y multimedia producidos por las plantillas de FFmpeg (`init-stream...` y `chunk-stream...`), con extensión `.m4s`. No se admitirán directorios, nombres arbitrarios ni extensiones adicionales. Si una prueba real de FFmpeg demuestra otra extensión de inicialización necesaria, se revisará expresamente esta regla antes de ampliarla.

6. Los tres parámetros deberán validarse antes de formar rutas. Se rechazarán `..`, separadores `/` y `\`, `%` y secuencias codificadas, nombres absolutos, caracteres de control y cualquier intento de atravesar directorios.

7. El recurso se construirá únicamente a partir de componentes validados, bajo `<STREAMING_STORAGE_ROOT>/<user_id>/<video_id>/dash/`.

8. Se verificará que la ruta resuelta permanezca dentro del directorio permitido mediante comprobación canónica por componentes. Los enlaces simbólicos o *junctions* que conduzcan fuera del almacenamiento permitido no se servirán.

9. Solo se servirán archivos regulares accesibles. No se devolverán directorios, enlaces a ubicaciones externas, archivos originales ni recursos ajenos a MPEG-DASH.

10. El manifiesto y sus segmentos compartirán la misma base HTTP. Así, las referencias relativas que genera FFmpeg funcionarán sin reescritura del MPD.

11. Se reutilizará la capacidad de Crow para servir archivos desde disco (`set_static_file_info` o equivalente comprobado), sin construir un `std::string` que contenga todo el archivo para cada solicitud.

12. Los archivos se tratarán como recursos de solo lectura: una petición de reproducción no creará, modificará ni eliminará artefactos.

13. El servidor conservará su funcionamiento multihilo; el controlador no añadirá procesos de transcodificación ni hilos propios innecesarios durante cada `GET`.

14. Esta versión garantiza la entrega completa mediante `GET`; no se promete soporte de `HEAD`, `Range`, `206 Partial Content` ni caché persistente hasta que una integración real con el reproductor demuestre su necesidad. No se anunciará soporte de rangos si no está implementado.

15. Se mantendrá la instrumentación HTTP de `Telemetry` y `HttpMetricsMiddleware`, sin eliminar ni sustituir OpenTelemetry.

## 5. Manejo de errores

El endpoint deberá controlar los errores sin provocar el cierre inesperado del servidor ni revelar información sensible del sistema de archivos.

### 5.1. Identificador o nombre de recurso inválido

Si `user_id`, `video_id` o `filename` no cumple las reglas de la sección 4, la solicitud deberá rechazarse con `400 Bad Request` y un cuerpo JSON como:

```json
{
  "error": "invalid_resource"
}
```

### 5.2. Video o recurso inexistente

Si no existe el video, el directorio DASH, el manifiesto o el segmento solicitado, el servidor devolverá `404 Not Found`:

```json
{
  "error": "resource_not_found"
}
```

La solicitud no desencadenará una transcodificación automática.

### 5.3. Ruta fuera del almacenamiento o recurso no permitido

Si el archivo es un directorio, no es regular, no pertenece a DASH o una ruta canónica o enlace intenta salir del almacenamiento autorizado, deberá rechazarse sin servir ningún contenido.

Se utilizará `404 Not Found` para no exponer rutas ajenas.

### 5.4. Error de lectura o almacenamiento

Si ocurre un fallo interno inesperado de lectura o acceso a un recurso permitido, el servidor deberá responder `500 Internal Server Error` mediante JSON, por ejemplo:

```json
{
  "error": "resource_unavailable"
}
```

Los mensajes HTTP no incluirán rutas absolutas ni detalles internos del sistema.

### 5.5. Método no admitido

El contrato define `GET`.

Los demás métodos seguirán el comportamiento estándar del router Crow; no se implementarán métodos adicionales por defecto.

### 5.6. Resultado de los errores

Los errores controlados utilizarán `Content-Type: application/json` y códigos estables.

La API no deberá devolver bytes de un archivo parcial como si la solicitud hubiese sido exitosa.

## 6. Restricciones técnicas

### 6.1. Lenguaje y herramientas

- La implementación deberá utilizar C++20 y CMake.
- Se reutilizará Crow como servidor HTTP y `std::filesystem` para la resolución de rutas.
- Se mantendrá MPEG-DASH como formato de distribución; FFmpeg seguirá siendo responsabilidad del transcodificador existente.
- Se utilizarán GoogleTest y las herramientas de pruebas ya presentes.
- No se incorporarán frameworks HTTP, bibliotecas de streaming ni gestores de dependencias nuevos.

### 6.2. Arquitectura

- La lógica de validación y resolución segura de recursos se separará del controlador HTTP.
- Se reutilizarán las convenciones de POO y los patrones del módulo `cpp/streaming-api/`.
- No se modificarán los contratos públicos de `FFmpegTranscoder`, `UploadService` ni `VideoStorage` salvo necesidad justificada y acordada.
- No se duplicará lógica existente ni se realizarán refactorizaciones ajenas al objetivo.

### 6.3. Configuración

- Se reutilizarán `STREAMING_STORAGE_ROOT` y `STREAMING_PORT` (valor por defecto `18082`).
- No se introducirán rutas absolutas específicas de una computadora ni credenciales incrustadas.
- La solución deberá procurar compatibilidad con Windows y Linux.
- Los artefactos de compilación y los datos de prueba se mantendrán fuera del repositorio.

### 6.4. Restricciones del repositorio

- El desarrollo se realizará en `feature/DIPT-27`.
- Los cambios de código se limitarán a `cpp/streaming-api/` y la documentación propia de DIPT-27.
- No se modificarán `cpp/CMakeLists.txt`, `cpp/vcpkg.json`, la CI, los módulos Users/Metadata ni archivos compartidos sin autorización específica.
- No se modificarán las especificaciones de DIPT-19 ni DIPT-24; sus cambios locales preexistentes deberán permanecer intactos.
- Las modificaciones de compilación, de ser necesarias, se harán únicamente en `cpp/streaming-api/CMakeLists.txt`.

### 6.5. Uso de agentes de IA

- Antes de implementar, el agente consultará `SPEC.md`, esta especificación y los contratos existentes de DIPT-19 y DIPT-24.
- Podrá implementar y probar autónomamente dentro del alcance aprobado, sin autorizaciones rutinarias por comando.
- Deberá informar los archivos modificados, decisiones técnicas, resultados de pruebas y limitaciones.
- Los cambios importantes en módulos compartidos o fuera de alcance requerirán aprobación explícita.
- No se hará `push` ni Pull Request sin autorización del desarrollador.

### 6.6. Entrega de archivos y seguridad

- Los archivos no deberán leerse completos en memoria para preparar la respuesta HTTP cuando Crow permita servirlos desde disco.
- La validación canónica deberá comprobar la pertenencia por componentes de ruta, no por prefijos de texto.
- La validación frente a symlinks no garantiza por sí sola protección completa contra cambios concurrentes de rutas (*TOCTOU*).
- El almacenamiento servido deberá estar controlado por el servicio; mecanismos de apertura resistentes a carreras frente a actores locales no confiables quedan fuera de esta primera tarea.
- No existe autenticación ni autorización real en este contrato. Conocer `user_id` y `video_id` no constituye una comprobación de permisos.
- No se considerará apto para exposición pública sin una capa de control de acceso.

### 6.7. Integración con otros módulos

- DIPT-19 genera los artefactos MPEG-DASH en el directorio que se le indique.
- DIPT-24 almacena el video original, pero no ejecuta la transcodificación automáticamente.
- DIPT-27 distribuye artefactos DASH ya publicados bajo la estructura definida en la sección 3.3.
- La publicación automática de `dash/`, la asociación con `url_stream` de Metadata y el reproductor web quedan pendientes de sus integraciones correspondientes.
- El manifiesto deberá conservar sus rutas relativas y no hará falta reescribirlo si se publica junto a sus segmentos.

### 6.8. Documentación del código

- Las clases, interfaces y métodos públicos nuevos deberán documentarse mediante Doxygen en español.
- Los comentarios explicarán contratos, parámetros, resultados y decisiones no evidentes, sin repetir el código de forma redundante.
- Los nombres de clases, funciones y variables se mantendrán en inglés.
- La documentación deberá declarar las limitaciones de autenticación, integración y compatibilidad de clientes que no se hayan probado.

### 6.9. Pruebas

- Pruebas unitarias de identificadores, UUID, nombres permitidos y rutas inseguras o codificadas.
- Pruebas de integración HTTP con Crow para MPD, inicialización y al menos dos segmentos, verificando los MIME y la igualdad byte a byte.
- Pruebas de `400`, `404` y `500` en escenarios reproducibles, y rechazo de rutas fuera del almacenamiento, archivos no regulares y symlinks/junctions cuando el sistema permita prepararlos.
- Prueba de que los recursos referenciados por el MPD se pueden solicitar desde la misma base HTTP.
- Prueba básica de solicitudes concurrentes y comprobación del mecanismo de entrega desde disco.
- Regresión de las pruebas existentes de DIPT-19 y DIPT-24.
- Compilación real con herramientas y dependencias existentes; no se declarará comprobada una plataforma que no haya sido probada.

## 7. Criterios de aceptación

La tarea DIPT-27 se considerará completada cuando se cumplan las siguientes condiciones:

1. `streaming-api` compila correctamente en C++20 con CMake, utilizando las dependencias existentes y sin modificar otros módulos.

2. El endpoint `GET /users/<user_id>/videos/<video_id>/dash/<filename>` entrega un `manifest.mpd` existente con `200 OK`, `Content-Type: application/dash+xml` y contenido idéntico al archivo almacenado.

3. El endpoint permite obtener un segmento de inicialización y al menos dos segmentos multimedia `.m4s` con `200 OK`, `Content-Type: video/iso.segment` y bytes idénticos a los originales.

4. Las referencias relativas del manifiesto se resuelven correctamente desde la misma base HTTP, sin reescribir el MPD.

5. Los identificadores y nombres inválidos, intentos de *path traversal*, escapes codificados y rutas fuera de la raíz se rechazan sin divulgar archivos ajenos al almacenamiento.

6. Los recursos inexistentes, directorios y archivos no permitidos reciben las respuestas de error definidas en la sección 5, sin provocar fallos inesperados del servidor.

7. La entrega de recursos aprovecha el mecanismo de archivos de Crow y evita cargar por completo cada segmento en memoria de aplicación para construir la respuesta.

8. La instrumentación existente de OpenTelemetry y las métricas HTTP se conservan durante las solicitudes de reproducción.

9. Se incluyen y ejecutan pruebas unitarias y de integración HTTP, y las pruebas de regresión relevantes de DIPT-19 y DIPT-24 continúan aprobadas.

10. Se comprueba la distribución con artefactos MPEG-DASH reales generados previamente mediante FFmpeg, diferenciándola de la transcodificación automática, que está fuera de alcance.

11. La documentación identifica claramente la ubicación propuesta de `dash/`, las integraciones pendientes con carga, Metadata y frontend, y la ausencia de autenticación y autorización.

12. La implementación cumple las restricciones y convenciones de `SPEC.md`, mantiene los cambios dentro del módulo asignado y no introduce tecnologías nuevas innecesarias.

**Nota de integración:** la prueba de distribución con artefactos previamente generados permite validar DIPT-27 de manera independiente. La reproducción completa de un video recién cargado dependerá de la futura integración entre carga, transcodificación, Metadata y reproductor.
