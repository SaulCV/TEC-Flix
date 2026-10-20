/**
 * @file SystemProcessRunnerTest.cpp
 * @brief Pruebas de SystemProcessRunner usando el propio ejecutable como proceso auxiliar.
 *
 * No requiere FFmpeg ni shells: cada prueba reinvoca este binario con el modificador
 * "--child" (ver TestChildMain.cpp). Cubre éxito, códigos de salida, ejecutables
 * inexistentes, argumentos especiales, captura simultánea de streams, volúmenes
 * grandes de salida y errores de lanzamiento.
 */

#include "streaming/SystemProcessRunner.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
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

#else

#include <unistd.h>

#endif

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

/**
 * @brief Obtiene la ruta absoluta del propio ejecutable de pruebas.
 * @return Ruta del ejecutable en UTF-8; cadena vacía si no se puede determinar.
 */
std::string selfExecutablePath() {
#ifdef _WIN32
    std::vector<wchar_t> buffer(32768);
    const DWORD len =
        GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (len == 0 || len >= buffer.size()) {
        return {};
    }
    const int utf8Size =
        WideCharToMultiByte(CP_UTF8, 0, buffer.data(), static_cast<int>(len),
                            nullptr, 0, nullptr, nullptr);
    if (utf8Size <= 0) {
        return {};
    }
    std::string path(static_cast<std::size_t>(utf8Size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, buffer.data(), static_cast<int>(len),
                        path.data(), utf8Size, nullptr, nullptr);
    return path;
#else
    std::vector<char> buffer(4096);
    const ssize_t len = ::readlink("/proc/self/exe", buffer.data(), buffer.size() - 1);
    if (len <= 0) {
        return {};
    }
    buffer[static_cast<std::size_t>(len)] = '\0';
    return std::string(buffer.data(), static_cast<std::size_t>(len));
#endif
}

/**
 * @brief Invoca el ejecutable de pruebas en modo hijo con los argumentos dados.
 * @param runner Instancia del runner bajo prueba.
 * @param childArgs Argumentos que siguen a "--child".
 * @return Resultado del proceso auxiliar.
 */
ProcessResult runChild(SystemProcessRunner& runner, const std::vector<std::string>& childArgs) {
    std::vector<std::string> args;
    args.reserve(childArgs.size() + 1);
    args.emplace_back("--child");
    args.insert(args.end(), childArgs.begin(), childArgs.end());
    return runner.run(selfExecutablePath(), args);
}

/**
 * @brief Une argumentos con saltos de línea, como los imprime el modo echo-args.
 * @param values Argumentos esperados.
 * @return Cadena esperada en stdout.
 */
std::string expectedEchoLines(const std::vector<std::string>& values) {
    std::string expected;
    for (const std::string& value : values) {
        expected += value;
        expected += '\n';
    }
    return expected;
}

/**
 * @brief Normaliza los saltos de línea CRLF a LF para comparaciones.
 *
 * En Windows el CRT del hijo escribe \r\n (modo texto) mientras que en POSIX escribe
 * \n; convertir cada par \r\n en \n permite comparar el contenido sin depender de la
 * plataforma. Solo se transforman pares \r\n: cualquier otro carácter se conserva
 * intacto para no enmascarar diferencias reales en los datos.
 *
 * @param text Cadena de entrada (salida capturada o valor esperado).
 * @return Cadena con saltos de línea normalizados a \n.
 */
std::string normalizeNewlines(const std::string& text) {
    std::string normalized;
    normalized.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r' && i + 1 < text.size() && text[i + 1] == '\n') {
            normalized.push_back('\n');
            ++i;  // Saltar el \n del par \r\n.
        } else {
            normalized.push_back(text[i]);
        }
    }
    return normalized;
}

} // namespace

TEST(SystemProcessRunnerTest, SuccessfulExecutionCapturesOutput) {
    SystemProcessRunner runner;
    const ProcessResult result = runChild(runner, {"echo-args", "hello", "world"});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_TRUE(result.hasExitedSuccessfully());
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_EQ(normalizeNewlines(result.standardOutput),
              normalizeNewlines(expectedEchoLines({"hello", "world"})));
    EXPECT_TRUE(result.standardError.empty());
}

TEST(SystemProcessRunnerTest, NonZeroExitCodeIsReported) {
    SystemProcessRunner runner;
    const ProcessResult result = runChild(runner, {"exit", "7"});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_FALSE(result.hasExitedSuccessfully());
    EXPECT_EQ(result.exitCode, 7);
    EXPECT_NE(result.standardOutput.find("child-stdout-marker"), std::string::npos);
    EXPECT_NE(result.standardError.find("child-stderr-marker"), std::string::npos);
}

TEST(SystemProcessRunnerTest, MissingExecutableIsDetected) {
    SystemProcessRunner runner;
    const ProcessResult result = runner.run("tecflix_no_such_binary_xyz_12345", {});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::ExecutableNotFound);
    EXPECT_EQ(result.exitCode, -1);
    EXPECT_FALSE(result.hasExitedSuccessfully());
}

TEST(SystemProcessRunnerTest, ArgumentsWithSpacesAndSpecialCharactersArePreserved) {
    // Sin shell: caracteres como |, &, %, $() deben llegar intactos al hijo.
    const std::vector<std::string> specialArgs = {
        "hello world",
        "a&b",
        "x|y",
        "100%",
        "quote\"inside",
        "back\\slash",
        "trailing\\",
        "path with space\\",
        "semi;colon",
        "$(echo hi)",
        "<tag>",
        "^caret",
        "tab\there",
    };

    SystemProcessRunner runner;
    const ProcessResult result = runChild(
        runner, [&specialArgs] {
            std::vector<std::string> args{"echo-args"};
            args.insert(args.end(), specialArgs.begin(), specialArgs.end());
            return args;
        }());

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_EQ(normalizeNewlines(result.standardOutput),
              normalizeNewlines(expectedEchoLines(specialArgs)));
}

TEST(SystemProcessRunnerTest, SimultaneousStdoutAndStderrAreCaptured) {
    SystemProcessRunner runner;
    const ProcessResult result = runChild(runner, {"exit", "0"});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_NE(result.standardOutput.find("child-stdout-marker"), std::string::npos);
    EXPECT_NE(result.standardError.find("child-stderr-marker"), std::string::npos);
}

TEST(SystemProcessRunnerTest, LargeOutputOnBothStreamsDoesNotDeadlock) {
    // 1 MiB por stream: muy por encima de la capacidad de un pipe (64 KiB típicos),
    // ejercita los hilos lectores; si hubiera bloqueo, la prueba no terminaría.
    constexpr std::size_t kLargeOutputStreamBytes = 1u << 20;

    SystemProcessRunner runner;
    const ProcessResult result = runChild(
        runner, {"big-output", std::to_string(kLargeOutputStreamBytes)});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_EQ(result.exitCode, 0);
    ASSERT_EQ(result.standardOutput.size(), kLargeOutputStreamBytes);
    ASSERT_EQ(result.standardError.size(), kLargeOutputStreamBytes);
    EXPECT_EQ(result.standardOutput.find_first_not_of('A'), std::string::npos);
    EXPECT_EQ(result.standardError.find_first_not_of('B'), std::string::npos);
}

TEST(SystemProcessRunnerTest, EmptyArgumentIsPreserved) {
    SystemProcessRunner runner;
    const ProcessResult result = runChild(runner, {"echo-args", "", "after"});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_EQ(normalizeNewlines(result.standardOutput), normalizeNewlines("\nafter\n"));
}

TEST(SystemProcessRunnerTest, UnicodeArgumentsReachTheProcessIntact) {
    // echo-cmdline evita la conversión ANSI del CRT en Windows: la sonda imprime la
    // línea de comandos ancha (GetCommandLineW) convertida a UTF-8, de modo que se
    // verifica el quoting y la conversión UTF-8 -> UTF-16 hechas por el runner.
    SystemProcessRunner runner;
    const ProcessResult result = runChild(
        runner, {"echo-cmdline", "niño", "áéíóú", "日本語"});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::Launched);
    EXPECT_EQ(result.exitCode, 0);
    EXPECT_NE(result.standardOutput.find("niño"), std::string::npos);
    EXPECT_NE(result.standardOutput.find("áéíóú"), std::string::npos);
    EXPECT_NE(result.standardOutput.find("日本語"), std::string::npos);
}

TEST(SystemProcessRunnerTest, EmptyExecutableIsRejected) {
    SystemProcessRunner runner;
    const ProcessResult result = runner.run("", {});

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::ExecutableNotFound);
    EXPECT_EQ(result.exitCode, -1);
    EXPECT_FALSE(result.hasExitedSuccessfully());
}

TEST(SystemProcessRunnerTest, NonExecutableFileFailsToLaunch) {
    // Archivo existente pero no ejecutable: sin permiso de ejecución (POSIX) o sin
    // formato PE válido (Windows) -> el lanzamiento debe fallar, no "tener éxito".
    const auto uniqueSuffix =
        std::chrono::steady_clock::now().time_since_epoch().count();
    const std::filesystem::path tempFile =
        std::filesystem::temp_directory_path() /
        ("tecflix_spr_nonexec_" + std::to_string(uniqueSuffix) + ".bin");
    {
        std::ofstream out(tempFile);
        out << "definitely not an executable";
    }
#ifndef _WIN32
    std::filesystem::permissions(
        tempFile, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
#endif

    SystemProcessRunner runner;
    const ProcessResult result = runner.run(tempFile.string(), {});

    std::error_code ec;
    std::filesystem::remove(tempFile, ec);

    EXPECT_EQ(result.launchStatus, ProcessLaunchStatus::LaunchFailed);
    EXPECT_EQ(result.exitCode, -1);
    EXPECT_FALSE(result.hasExitedSuccessfully());
}

} // namespace tecflix::streaming
