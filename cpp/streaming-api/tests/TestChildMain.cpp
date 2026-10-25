/**
 * @file TestChildMain.cpp
 * @brief Punto de entrada personalizado de las pruebas de SystemProcessRunner.
 *
 * El mismo ejecutable de pruebas actúa como proceso auxiliar: cuando se invoca con el
 * modificador "--child", ejecuta el modo de sonda solicitado y termina sin correr
 * GoogleTest. Esto permite probar el runner sin depender de shells ni de binarios
 * externos como FFmpeg.
 *
 * Modos disponibles (argv[2]):
 * - echo-args: imprime cada argumento (argv[3..]) en su propia línea de stdout.
 * - echo-cmdline: imprime la línea de comandos completa en UTF-8 (en Windows usa
 *   GetCommandLineW para validar el quoting del runner sin la conversión ANSI del CRT).
 * - exit: escribe marcadores en stdout y stderr y termina con el código indicado.
 * - big-output: escribe grandes volúmenes intercalados en stdout y stderr para
 *   detectar bloqueos por llenado de pipes.
 */

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#endif

#include <gtest/gtest.h>

namespace {

/// Tamaño de cada fragmento escrito por el modo big-output (en bytes).
constexpr std::size_t kBigOutputChunkSize = 4096;

/**
 * @brief Obtiene la línea de comandos completa del proceso en UTF-8.
 * @param argc Cantidad de argumentos de línea de comandos.
 * @param argv Argumentos de línea de comandos (usados en POSIX para reconstruir la línea).
 * @return Cadena UTF-8; en Windows proviene de GetCommandLineW, en POSIX se reconstruye argv.
 */
std::string currentCommandLineUtf8(int argc, char** argv) {
#ifdef _WIN32
    (void)argc;
    (void)argv;
    const wchar_t* wide = GetCommandLineW();
    const int utf8Size =
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    if (utf8Size <= 0) {
        return {};
    }
    // utf8Size incluye el '\0' terminador.
    std::string commandLine(static_cast<std::size_t>(utf8Size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, commandLine.data(), utf8Size, nullptr, nullptr);
    commandLine.pop_back();
    return commandLine;
#else
    std::string joined;
    for (int i = 1; i < argc; ++i) {
        if (i > 1) {
            joined.push_back(' ');
        }
        joined += argv[i];
    }
    return joined;
#endif
}

/**
 * @brief Modo echo-args: imprime cada argumento en su propia línea de stdout.
 * @param argc Cantidad de argumentos de línea de comandos.
 * @param argv Argumentos de línea de comandos.
 * @return Código de salida 0.
 */
int runChildEchoArgs(int argc, char** argv) {
    for (int i = 3; i < argc; ++i) {
        std::fwrite(argv[i], 1, std::string_view(argv[i]).size(), stdout);
        std::fputc('\n', stdout);
    }
    std::fflush(stdout);
    return 0;
}

/**
 * @brief Modo echo-cmdline: imprime la línea de comandos completa en UTF-8.
 * @param argc Cantidad de argumentos de línea de comandos.
 * @param argv Argumentos de línea de comandos.
 * @return Código de salida 0.
 */
int runChildEchoCommandLine(int argc, char** argv) {
    const std::string commandLine = currentCommandLineUtf8(argc, argv);
    std::fwrite(commandLine.data(), 1, commandLine.size(), stdout);
    std::fputc('\n', stdout);
    std::fflush(stdout);
    return 0;
}

/**
 * @brief Modo exit: escribe marcadores en stdout y stderr y termina con el código dado.
 * @param code Código de salida que debe reportar el proceso.
 * @return El código de salida indicado.
 */
int runChildExit(int code) {
    std::fputs("child-stdout-marker\n", stdout);
    std::fflush(stdout);
    std::fputs("child-stderr-marker\n", stderr);
    std::fflush(stderr);
    return code;
}

/**
 * @brief Modo big-output: escribe bytes intercalados en stdout y stderr.
 * @param streamBytes Cantidad de bytes a escribir en cada stream.
 * @return Código de salida 0.
 */
int runChildBigOutput(std::size_t streamBytes) {
    const std::string outChunk(kBigOutputChunkSize, 'A');
    const std::string errChunk(kBigOutputChunkSize, 'B');
    std::size_t outRemaining = streamBytes;
    std::size_t errRemaining = streamBytes;
    while (outRemaining > 0 || errRemaining > 0) {
        // Alternar escrituras para ejercer la captura concurrente de ambos streams.
        if (outRemaining > 0) {
            const std::size_t n = std::min(kBigOutputChunkSize, outRemaining);
            std::fwrite(outChunk.data(), 1, n, stdout);
            std::fflush(stdout);
            outRemaining -= n;
        }
        if (errRemaining > 0) {
            const std::size_t n = std::min(kBigOutputChunkSize, errRemaining);
            std::fwrite(errChunk.data(), 1, n, stderr);
            std::fflush(stderr);
            errRemaining -= n;
        }
    }
    return 0;
}

/**
 * @brief Despacha el modo de sonda solicitado por argv[2].
 * @param argc Cantidad de argumentos de línea de comandos.
 * @param argv Argumentos de línea de comandos.
 * @return Código de salida del modo ejecutado; 2 si el modo es desconocido.
 */
int runChildMode(int argc, char** argv) {
    const std::string_view mode(argv[2]);
    if (mode == "echo-args") {
        return runChildEchoArgs(argc, argv);
    }
    if (mode == "echo-cmdline") {
        return runChildEchoCommandLine(argc, argv);
    }
    if (mode == "exit" && argc >= 4) {
        return runChildExit(std::atoi(argv[3]));
    }
    if (mode == "big-output" && argc >= 4) {
        return runChildBigOutput(static_cast<std::size_t>(std::atoll(argv[3])));
    }
    std::fputs("Unknown child mode\n", stderr);
    std::fflush(stderr);
    return 2;
}

} // namespace

/**
 * @brief Punto de entrada del ejecutable de pruebas.
 *
 * Con "--child" actúa como proceso auxiliar; en caso contrario inicializa GoogleTest
 * y ejecuta todas las pruebas registradas.
 */
int main(int argc, char** argv) {
    if (argc >= 3 && std::string_view(argv[1]) == "--child") {
        return runChildMode(argc, argv);
    }
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
