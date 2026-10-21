#pragma once

#include "streaming/IProcessRunner.hpp"

#include <string>
#include <vector>

namespace tecflix::streaming {

/**
 * @brief Implementación de IProcessRunner basada en las primitivas nativas del sistema operativo.
 *
 * Ejecuta procesos externos de forma segura, sin shells intermedias, en Windows
 * (CreateProcessW) y en sistemas POSIX como Linux (fork + execvp). Captura stdout y
 * stderr mediante dos hilos lectoras independientes para evitar bloqueos por llenado
 * de buffers de pipe cuando ambas salidas producen mucha información.
 */
class SystemProcessRunner final : public IProcessRunner {
public:
    /**
     * @brief Constructor por defecto.
     */
    SystemProcessRunner() = default;

    // No es copiable ni movible: no gestiona estado que lo justifique.
    SystemProcessRunner(const SystemProcessRunner&) = delete;
    SystemProcessRunner& operator=(const SystemProcessRunner&) = delete;
    SystemProcessRunner(SystemProcessRunner&&) = delete;
    SystemProcessRunner& operator=(SystemProcessRunner&&) = delete;

    /**
     * @brief Ejecuta un programa externo pasando argumentos de forma vectorizada y segura.
     *
     * En Windows construye una línea de comandos citada según las reglas del runtime de C
     * de Microsoft (CommandLineToArgvW) y llama a CreateProcessW sin invocar shell. En POSIX
     * utiliza fork() y execvp() con un arreglo argv nativo, por lo que no requiere escaping.
     *
     * @param executable Ruta o nombre del archivo ejecutable.
     * @param arguments Lista de parámetros individuales pasados al proceso.
     * @return Estructura ProcessResult con el estado del lanzamiento, código de salida y salidas capturadas.
     */
    [[nodiscard]] ProcessResult run(
        const std::string& executable,
        const std::vector<std::string>& arguments
    ) override;
};

} // namespace tecflix::streaming
