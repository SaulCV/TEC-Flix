### Fecha: 18/10/26

# DIPT-19 — Transcodificación de video a MPEG-DASH

## 1. Objetivo

Implementar un componente en C++20 que permita transcodificar archivos de video mediante FFmpeg y generar una salida compatible con el estándar MPEG-DASH.

El componente recibirá la ruta de un archivo de video de entrada y un directorio de destino, ejecutará el proceso de transcodificación y generará un manifiesto `.mpd` junto con los segmentos multimedia necesarios para su posterior reproducción.

La implementación debe seguir el paradigma de POO y permitir realizar pruebas de manera independiente.

## 2. Alcance

Esta tarea incluye:

- Validar la existencia del archivo de entrada.
- Ejecutar FFmpeg desde C++ para realizar la transcodificación.
- Generar archivos MPEG-DASH.
- Detectar y reportar errores durante el proceso.
- Verificar que se generaron los archivos esperados.

Esta tarea no incluye:

- Implementar endpoints HTTP.
- Recibir videos mediante una aplicación web.
- Validar cuotas de almacenamiento de usuarios.
- Integrar la API de Metadata.
- Implementar la entrega de segmentos mediante HTTP.

Estas funcionalidades se abordarán en tareas posteriores.

## 3. Entradas y salidas

### 3.1. Entradas

El componente recibirá:

- Ruta del archivo de video original.
- Ruta del directorio donde se almacenará el resultado de la transcodificación.

Inicialmente se utilizarán archivos MP4 como formato de entrada para las pruebas.

### 3.2. Salidas

Cuando la transcodificación termine correctamente, el componente deberá generar:

- Un manifiesto MPEG-DASH con extensión `.mpd`.
- Los segmentos multimedia necesarios para la reproducción del video.
- Un resultado que indique si la operación fue exitosa.

Los archivos generados deberán almacenarse en el directorio de destino indicado.

### 3.3. Resultado de la operación

El componente deberá permitir identificar si la transcodificación finalizó correctamente o si ocurrió algún error.

## 4. Reglas de funcionamiento

1. El componente deberá comprobar que el archivo de entrada existe y es accesible antes de comenzar la transcodificación.

2. El componente utilizará FFmpeg para convertir el video al formato MPEG-DASH.

3. La implementación inicial utilizará el códec H.264 para video y AAC para audio, cuando el archivo original contenga audio.

4. Los segmentos tendrán una duración objetivo de 4 segundos, siempre que las características del video permitan generarlos con esa duración.

5. El componente deberá crear el directorio de destino cuando este no exista.

6. El manifiesto y los segmentos generados deberán almacenarse en el directorio de destino especificado.

7. El componente deberá comprobar que FFmpeg finalizó correctamente y que se generó el manifiesto esperado.

8. El componente deberá informar el resultado de la operación sin finalizar inesperadamente la aplicación ante errores controlables.

9. No se implementarán múltiples perfiles de resolución en esta primera tarea. Esta capacidad podrá incorporarse posteriormente para mejorar la reproducción adaptativa.

## 5. Manejo de errores

El componente deberá detectar y gestionar los errores que puedan ocurrir antes y durante la transcodificación.

### 5.1. Archivo de entrada inexistente

Si el archivo especificado no existe, el componente deberá cancelar la operación e informar que no se encontró el archivo.

### 5.2. Archivo inválido o dañado

Si FFmpeg no puede interpretar o procesar el archivo de entrada, el componente deberá reportar el fallo sin indicar que la transcodificación fue exitosa.

### 5.3. FFmpeg no disponible

Si el ejecutable de FFmpeg no está instalado o no puede ejecutarse, el componente deberá informar que la herramienta no está disponible.

### 5.4. Error de almacenamiento

Si no es posible crear el directorio de destino o escribir los archivos de salida, el componente deberá cancelar la operación e informar el error.

### 5.5. Fallo durante la transcodificación

Si FFmpeg finaliza con un código de error, el componente deberá reportar que la transcodificación falló.

No deberá considerar exitosa una operación únicamente porque se haya creado algún archivo de salida.

### 5.6. Resultado de los errores

Los errores deberán comunicarse mediante un resultado identificable que permita conocer si la operación tuvo éxito o falló, junto con una descripción del problema.

La implementación deberá gestionar los errores esperados sin provocar el cierre inesperado de la aplicación.

## 6. Restricciones técnicas

### 6.1. Lenguaje y herramientas

- La implementación deberá utilizar C++20.
- Se utilizará CMake como sistema de compilación.
- La transcodificación se realizará mediante FFmpeg.
- El formato de salida será MPEG-DASH.
- La implementación deberá seguir el paradigma de programación orientada a objetos (POO).

### 6.2. Arquitectura

- El código deberá separar la lógica de transcodificación de la ejecución de procesos externos.
- Las clases deberán tener responsabilidades claras.
- Se evitará el código duplicado, los números mágicos y las variables globales.
- La implementación deberá facilitar las pruebas unitarias mediante GoogleTest.
- No se incorporarán funcionalidades ajenas al alcance de DIPT-19.

### 6.3. Configuración

- Las rutas y configuraciones que deban variar entre entornos podrán recibirse como parámetros o mediante variables de entorno.
- No se utilizarán rutas absolutas específicas de una computadora.
- No se incluirán credenciales ni información sensible en el código.
- Se procurará la compatibilidad con Windows y Linux.

### 6.4. Restricciones del repositorio

- El desarrollo se realizará en la rama feature/DIPT-19.
- Las modificaciones deberán limitarse al módulo cpp/streaming-api/ y a la documentación correspondiente a esta tarea.
- La configuración de C++20 se realizará exclusivamente en cpp/streaming-api/CMakeLists.txt.
- No se modificará cpp/CMakeLists.txt ni la configuración de los módulos de Usuarios y Metadata.
- Cualquier cambio necesario en archivos compartidos deberá comunicarse y acordarse previamente con el equipo.

### 6.5. Uso de agentes de IA

- Los agentes deberán consultar SPEC.md y esta especificación antes de implementar.
- Antes de modificar archivos, deberán explicar qué cambios proponen y por qué.
- Toda modificación deberá contar con autorización del desarrollador.
- Los agentes deberán explicar las clases, funciones y dependencias que incorporen.
- El código generado deberá ser comprensible, bien comentado, mantenible y comprobable mediante pruebas.

### 6.6. Ejecución de FFmpeg

- El componente utilizará el ejecutable FFmpeg mediante un proceso externo.
- Si existe la variable de entorno FFMPEG_PATH, se utilizará para localizar el ejecutable.
- Si no está definida, se buscará FFmpeg mediante el PATH del sistema.
- Los argumentos del proceso deberán manejarse de forma segura, sin construir comandos concatenados para ejecutarlos mediante una shell.
- La implementación deberá admitir videos sin pista de audio.
- Se evitará utilizar mecanismos dependientes de un único sistema operativo.

### 6.7. Gestión de archivos generados

- Los archivos generados pertenecerán a la operación de transcodificación correspondiente.
- Ante un fallo, se limpiarán únicamente los archivos temporales o parciales creados por dicha operación.
- No se eliminarán archivos preexistentes ajenos a la operación.
- No se deberá sobrescribir contenido existente sin una política explícita de manejo de conflictos.

### 6.8. Documentación del código

- Las clases, interfaces y métodos públicos deberán documentarse mediante comentarios Doxygen en español.
- La documentación deberá explicar la responsabilidad de cada componente, sus parámetros, resultados y condiciones importantes.
- Las implementaciones que contengan lógica compleja deberán incluir comentarios que expliquen decisiones técnicas no evidentes.
- No se agregarán comentarios redundantes que simplemente repitan las instrucciones del código.
- Los nombres de clases, métodos y variables se mantendrán en inglés.
- Los agentes de IA deberán respetar estas convenciones en todas las implementaciones de DIPT-19.

## 7. Criterios de aceptación

La tarea DIPT-19 se considerará completada cuando se cumplan las siguientes condiciones:

1. El componente compila correctamente utilizando C++20 y CMake.

2. El programa recibe la ruta de un video MP4 y un directorio de destino.

3. El componente ejecuta FFmpeg y genera correctamente un manifiesto MPEG-DASH (.mpd) y los segmentos multimedia necesarios.

4. El manifiesto generado puede utilizarse para reproducir el video mediante un reproductor compatible con MPEG-DASH.

5. El componente identifica y reporta correctamente los errores definidos en la sección 5.

6. La implementación utiliza programación orientada a objetos y separa la lógica de transcodificación de la ejecución de procesos externos.

7. Se incluyen pruebas que comprueban los casos exitosos y los principales casos de error.

8. La configuración de C++20 se realiza únicamente en el módulo de Streaming, sin modificar la configuración de los demás módulos.

9. El código puede compilarse y ejecutarse en los entornos de desarrollo y evaluación previstos, con FFmpeg instalado y configurado correctamente.

10. La implementación cumple con las restricciones y convenciones establecidas en SPEC.md.
