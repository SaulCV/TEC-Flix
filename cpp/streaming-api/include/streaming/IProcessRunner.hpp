#pragma once

#include <string>
#include <vector>

namespace tecflix::streaming {

/**
 * @brief Estado del intento de inicio de un proceso en el sistema operativo.
 */
enum class ProcessLaunchStatus {
    Launched,           ///< El ejecutable se localizó y el proceso inició su ejecución.
    ExecutableNotFound, ///< El ejecutable no existe en la ruta dada ni en el PATH del sistema.
    LaunchFailed        ///< El sistema operativo denegó el inicio por permisos o falta de recursos.
};

/**
 * @brief Encapsula el resultado de la invocación de un proceso externo.
 *
 * Separa el resultado del arranque del proceso respecto al código de retorno del mismo,
 * permitiendo diagnosticar problemas de entorno independientemente de errores de aplicación.
 */
struct ProcessResult {
    ProcessLaunchStatus launchStatus{ProcessLaunchStatus::LaunchFailed}; ///< Estado de lanzamiento del binario.
    int exitCode{-1};                                                   ///< Código numérico de retorno del proceso.
    std::string standardOutput;                                          ///< Salida estándar capturada (stdout).
    std::string standardError;                                           ///< Salida de error capturada (stderr).

    /**
     * @brief Comprueba si el proceso arrancó correctamente y finalizó con código 0.
     * @return true si launchStatus es Launched y exitCode es 0; false en cualquier otro caso.
     */
    [[nodiscard]] bool hasExitedSuccessfully() const noexcept {
        return (launchStatus == ProcessLaunchStatus::Launched) && (exitCode == 0);
    }
};

/**
 * @brief Interfaz para la ejecución de procesos externos en el sistema operativo.
 *
 * Desacopla la invocación de comandos de la lógica de negocio, facilitando pruebas
 * unitarias mediante dobles de prueba (mocks) sin requerir binarios instalados.
 */
class IProcessRunner {
public:
    virtual ~IProcessRunner() = default;

    /**
     * @brief Ejecuta un programa externo pasando argumentos de forma vectorizada y segura.
     *
     * Evita la concatenación en consola y el uso de shells intermedias para prevenir inyecciones.
     * @param executable Ruta o nombre del archivo ejecutable.
     * @param arguments Lista de parámetros individuales pasados al proceso.
     * @return Estructura ProcessResult con el estado del lanzamiento, código de salida y salidas capturadas.
     */
    [[nodiscard]] virtual ProcessResult run(
        const std::string& executable,
        const std::vector<std::string>& arguments
    ) = 0;
};

} // namespace tecflix::streaming
