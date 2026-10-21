#include "streaming/SystemProcessRunner.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32

// Se requiere Windows Vista o superior para PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
// empleado para restringir la herencia de handles del hijo a estrictamente stdin,
// stdout y stderr.
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#else

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#endif

namespace tecflix::streaming {

namespace {

/// Tamaño del buffer de lectura para stdout/stderr (en bytes).
constexpr std::size_t kReadBufferSize = 4096;

// ---------------------------------------------------------------------------
// Clasificación de errores de lanzamiento
// ---------------------------------------------------------------------------

#ifdef _WIN32

/**
 * @brief Clasifica un código de error de Windows en un estado de lanzamiento.
 * @param error Código devuelto por GetLastError().
 * @return ProcessLaunchStatus correspondiente a la causa del fallo.
 */
ProcessLaunchStatus classifyWindowsLaunchError(DWORD error) {
    switch (error) {
        case ERROR_FILE_NOT_FOUND:
        case ERROR_PATH_NOT_FOUND:
        case ERROR_INVALID_NAME:
            return ProcessLaunchStatus::ExecutableNotFound;
        default:
            return ProcessLaunchStatus::LaunchFailed;
    }
}

/// Código de salida usado al terminar forzosamente un hijo tras un fallo interno.
constexpr DWORD kTerminatedExitCode = 137;

/// Tiempo máximo (ms) de espera tras TerminateProcess para no bloquearse indefinidamente.
constexpr DWORD kTerminationWaitMs = 5000;

// ---------------------------------------------------------------------------
// Manejo RAII de handles de Windows
// ---------------------------------------------------------------------------

/**
 * @brief Envoltorio RAII para un HANDLE de Windows que cierra el recurso en el destructor.
 */
class UniqueHandle {
public:
    UniqueHandle() = default;

    explicit UniqueHandle(HANDLE h) noexcept : m_handle(h) {}

    ~UniqueHandle() { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    UniqueHandle(UniqueHandle&& other) noexcept : m_handle(other.release()) {}

    UniqueHandle& operator=(UniqueHandle&& other) noexcept {
        if (this != &other) {
            reset(other.release());
        }
        return *this;
    }

    [[nodiscard]] HANDLE get() const noexcept { return m_handle; }

    [[nodiscard]] bool valid() const noexcept {
        return m_handle != nullptr && m_handle != INVALID_HANDLE_VALUE;
    }

    HANDLE release() noexcept {
        HANDLE h = m_handle;
        m_handle = nullptr;
        return h;
    }

    void reset(HANDLE h = nullptr) noexcept {
        if (valid()) {
            CloseHandle(m_handle);
        }
        m_handle = h;
    }

private:
    HANDLE m_handle{nullptr};
};

// ---------------------------------------------------------------------------
// Conversión UTF-8 a UTF-16
// ---------------------------------------------------------------------------

/**
 * @brief Convierte una cadena UTF-8 a UTF-16 usando la API de Windows.
 *
 * Utiliza MB_ERR_INVALID_CHARS para que una cadena que no es UTF-8 válido se reporte
 * como error en lugar de convertirse silenciosamente. El resultado es un std::optional
 * para distinguir un fallo de conversión de una cadena vacía legítima: si se devolviera
 * directamente un std::wstring vacío, un argumento no convertible se interpretaría como
 * un argumento vacío válido.
 *
 * @param input Cadena en codificación UTF-8.
 * @return std::wstring equivalente; std::nullopt si la conversión falla.
 */
std::optional<std::wstring> utf8ToWide(const std::string& input) {
    if (input.empty()) {
        return std::wstring{};
    }
    constexpr DWORD kFlags = MB_ERR_INVALID_CHARS;
    const int sizeNeeded = MultiByteToWideChar(CP_UTF8, kFlags, input.data(),
                                               static_cast<int>(input.size()),
                                               nullptr, 0);
    if (sizeNeeded <= 0) {
        return std::nullopt;
    }
    std::wstring output(static_cast<std::size_t>(sizeNeeded), L'\0');
    const int converted = MultiByteToWideChar(CP_UTF8, kFlags, input.data(),
                                              static_cast<int>(input.size()),
                                              output.data(), sizeNeeded);
    if (converted <= 0) {
        return std::nullopt;
    }
    return output;
}

// ---------------------------------------------------------------------------
// Citado de argumentos para CreateProcessW (reglas del runtime de C de Microsoft)
// ---------------------------------------------------------------------------

/**
 * @brief Aplica las reglas de escaping del runtime de C de Microsoft a un argumento.
 *
 * Reglas (idénticas a CommandLineToArgvW):
 * - Argumentos vacíos o con espacios/tabuladores/comillas se envuelven entre comillas.
 * - Cada comilla interna se escapa como \\".
 * - Las barras invertidas se duplican cuando preceden a una comilla o cierran el argumento.
 *
 * @param arg Argumento en forma ancha (UTF-16).
 * @return Argumento citado listo para insertarse en la línea de comandos.
 */
std::wstring quoteWindowsArgument(const std::wstring& arg) {
    if (!arg.empty() && arg.find_first_of(L" \t\"") == std::wstring::npos) {
        return arg;
    }
    std::wstring quoted;
    quoted.reserve(arg.size() + 2);
    quoted.push_back(L'"');

    std::size_t backslashes = 0;
    for (const wchar_t ch : arg) {
        if (ch == L'\\') {
            ++backslashes;
            continue;
        }
        if (ch == L'"') {
            // Duplicar las barras previas y escapar la comilla con una barra adicional.
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
        } else {
            quoted.append(backslashes, L'\\');
            quoted.push_back(ch);
        }
        backslashes = 0;
    }
    // Barras invertidas al final: duplicarlas para no escapar la comilla de cierre.
    quoted.append(backslashes * 2, L'\\');
    quoted.push_back(L'"');
    return quoted;
}

/**
 * @brief Construye la línea de comandos completa (ejecutable + argumentos) ya citada.
 * @param executable Ruta o nombre del ejecutable en UTF-8.
 * @param arguments Lista de argumentos individuales en UTF-8.
 * @return Línea de comandos ancha; std::nullopt si alguna conversión UTF-8→UTF-16 falla.
 */
std::optional<std::wstring> buildWindowsCommandLine(const std::string& executable,
                                                    const std::vector<std::string>& arguments) {
    std::optional<std::wstring> executableWide = utf8ToWide(executable);
    if (!executableWide.has_value()) {
        return std::nullopt;
    }
    std::wstring commandLine = quoteWindowsArgument(*executableWide);
    for (const auto& arg : arguments) {
        std::optional<std::wstring> argWide = utf8ToWide(arg);
        if (!argWide.has_value()) {
            return std::nullopt;
        }
        commandLine.push_back(L' ');
        commandLine.append(quoteWindowsArgument(*argWide));
    }
    return commandLine;
}

// ---------------------------------------------------------------------------
// Lectura de handles a string (hilo lector)
// ---------------------------------------------------------------------------

/**
 * @brief Lee un handle de Windows de forma bloqueante hasta EOF y acumula los datos en out.
 *
 * La finalización con FALSE es el caso normal: el cierre del extremo de escritura de la
 * pipe (por salida del hijo) produce un error de pipe roto que equivale a EOF.
 *
 * @param handle Handle heredado por el hijo (extremo de lectura de la pipe).
 * @param out Cadena donde se acumula la salida leída.
 */
void readHandleToString(HANDLE handle, std::string& out) {
    char buffer[kReadBufferSize];
    DWORD bytesRead = 0;
    while (ReadFile(handle, buffer, sizeof(buffer), &bytesRead, nullptr) && bytesRead > 0) {
        out.append(buffer, bytesRead);
    }
}

// ---------------------------------------------------------------------------
// Implementación principal en Windows
// ---------------------------------------------------------------------------

ProcessResult runWindowsProcess(const std::string& executable,
                                const std::vector<std::string>& arguments) {
    ProcessResult result;

    if (executable.empty()) {
        result.launchStatus = ProcessLaunchStatus::ExecutableNotFound;
        result.standardError = "Executable path is empty.";
        return result;
    }

    // Falla de conversión UTF-8→UTF-16: no se debe confundir con un argumento vacío.
    // No se declara const porque CreateProcessW exige un buffer mutable (LPWSTR).
    std::optional<std::wstring> commandLine =
        buildWindowsCommandLine(executable, arguments);
    if (!commandLine.has_value()) {
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            "Failed to convert the executable path or an argument from UTF-8 to UTF-16.";
        return result;
    }

    // Crear las tres pipes con handles NO heredables por defecto. Posteriormente solo se
    // marcarán como heredables los tres extremos que el hijo necesita (stdin read,
    // stdout write, stderr write) y se restringirá aún más la herencia con
    // PROC_THREAD_ATTRIBUTE_HANDLE_LIST, de modo que ningún otro handle del padre
    // (archivos abiertos, eventos, etc.) se filtre al proceso hijo.
    SECURITY_ATTRIBUTES inheritAttr{};
    inheritAttr.nLength = sizeof(inheritAttr);
    inheritAttr.bInheritHandle = FALSE;
    inheritAttr.lpSecurityDescriptor = nullptr;

    // Crear las tres pipes (stdout, stderr, stdin).
    UniqueHandle stdoutRead, stdoutWrite;
    UniqueHandle stderrRead, stderrWrite;
    UniqueHandle stdinRead, stdinWrite;

    auto createPipe = [&inheritAttr](UniqueHandle& read, UniqueHandle& write) -> bool {
        HANDLE r = nullptr;
        HANDLE w = nullptr;
        if (!CreatePipe(&r, &w, &inheritAttr, 0)) {
            return false;
        }
        read.reset(r);
        write.reset(w);
        return true;
    };

    if (!createPipe(stdoutRead, stdoutWrite) ||
        !createPipe(stderrRead, stderrWrite) ||
        !createPipe(stdinRead, stdinWrite)) {
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            std::system_category().message(static_cast<int>(GetLastError()));
        return result;
    }

    // Marcar como heredables únicamente los extremos que el hijo usará como descriptores
    // estándar. Si esta configuración falla, se aborta antes de lanzar cualquier proceso.
    if (!SetHandleInformation(stdinRead.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !SetHandleInformation(stdoutWrite.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !SetHandleInformation(stderrWrite.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
        const DWORD configError = GetLastError();
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            std::system_category().message(static_cast<int>(configError));
        return result;
    }

    // Cerrar el extremo de escritura de stdin en el padre: el hijo recibe EOF inmediato.
    stdinWrite.reset();

    // Configurar la información de arranque con las pipes asignadas a stdin/stdout/stderr.
    STARTUPINFOEXW startupInfoEx{};
    startupInfoEx.StartupInfo.cb = sizeof(startupInfoEx);
    startupInfoEx.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    startupInfoEx.StartupInfo.hStdInput = stdinRead.get();
    startupInfoEx.StartupInfo.hStdOutput = stdoutWrite.get();
    startupInfoEx.StartupInfo.hStdError = stderrWrite.get();

    // Lista explícita de handles heredables: con bInheritHandles=TRUE, Windows heredaría
    // todos los handles marcados; PROC_THREAD_ATTRIBUTE_HANDLE_LIST limita la herencia a
    // exactamente los tres handles de E/S indicados.
    SIZE_T attributeListSize = 0;
    // Primera llamada: calcula el tamaño requerido (falla con ERROR_INSUFFICIENT_BUFFER).
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attributeListSize);
    std::vector<std::byte> attributeStorage(attributeListSize);
    auto* attributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attributeStorage.data());

    if (!InitializeProcThreadAttributeList(attributeList, 1, 0, &attributeListSize)) {
        const DWORD attrError = GetLastError();
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            std::system_category().message(static_cast<int>(attrError));
        return result;
    }

    HANDLE inheritableHandles[] = {stdinRead.get(), stdoutWrite.get(), stderrWrite.get()};
    if (!UpdateProcThreadAttribute(attributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                   inheritableHandles, sizeof(inheritableHandles),
                                   nullptr, nullptr)) {
        const DWORD attrError = GetLastError();
        DeleteProcThreadAttributeList(attributeList);
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            std::system_category().message(static_cast<int>(attrError));
        return result;
    }
    startupInfoEx.lpAttributeList = attributeList;

    PROCESS_INFORMATION processInfo{};

    // lpApplicationName = nullptr: el ejecutable se extrae del primer token de la línea
    // de comandos ya citada, lo que unifica las reglas de parsing y permite la búsqueda
    // por PATH cuando el nombre no contiene directorio.
    const BOOL created = CreateProcessW(
        nullptr,
        commandLine->data(),
        nullptr,
        nullptr,
        TRUE,  // bInheritHandles (la lista de handles restringe qué se hereda realmente)
        EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &startupInfoEx.StartupInfo,
        &processInfo
    );

    const DWORD createError = created ? ERROR_SUCCESS : GetLastError();
    DeleteProcThreadAttributeList(attributeList);

    // Cerrar en el padre los extremos de escritura heredados por el hijo y el de lectura
    // de stdin (ya no se necesita). Si no se cierran, las pipes nunca llegan a EOF y los
    // hilos lectores se bloquearían indefinidamente.
    stdoutWrite.reset();
    stderrWrite.reset();
    stdinRead.reset();

    if (!created) {
        result.launchStatus = classifyWindowsLaunchError(createError);
        result.standardError =
            std::system_category().message(static_cast<int>(createError));
        return result;
    }

    // Hilos lectoras: capturan stdout y stderr en paralelo mientras el proceso corre,
    // evitando el deadlock clásico de llenado de buffer de pipe. La construcción de un
    // std::thread falla lanzando std::system_error; sin un manejo explícito, un hilo ya
    // creado quedaría joinable y su destructor provocaría std::terminate.
    std::string stdoutData;
    std::string stderrData;
    std::thread stdoutThread;
    std::thread stderrThread;
    try {
        stdoutThread = std::thread([&] { readHandleToString(stdoutRead.get(), stdoutData); });
    } catch (const std::system_error& ex) {
        // Ningún hilo leyendo: terminar el hijo de forma forzada (su escritura en la pipe
        // podría quedar bloqueada de todos modos) y esperar con tope de tiempo para no
        // bloquear indefinidamente al llamador. Los handles y pipes se liberan por RAII.
        TerminateProcess(processInfo.hProcess, kTerminatedExitCode);
        WaitForSingleObject(processInfo.hProcess, kTerminationWaitMs);
        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::string("Failed to create capture thread: ") + ex.what();
        return result;
    }
    try {
        stderrThread = std::thread([&] { readHandleToString(stderrRead.get(), stderrData); });
    } catch (const std::system_error& ex) {
        // El hilo de stdout sigue drenando su pipe: terminar el hijo de forma forzada,
        // esperar con tope de tiempo, unir el hilo activo (recibirá EOF al cerrarse los
        // handles del hijo) y liberar recursos.
        TerminateProcess(processInfo.hProcess, kTerminatedExitCode);
        WaitForSingleObject(processInfo.hProcess, kTerminationWaitMs);
        CloseHandle(processInfo.hThread);
        CloseHandle(processInfo.hProcess);
        if (stdoutThread.joinable()) {
            stdoutThread.join();
        }
        stdoutRead.reset();
        stderrRead.reset();
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::string("Failed to create capture thread: ") + ex.what();
        return result;
    }

    // Esperar a que el proceso hijo finalice y comprobar el resultado de la espera.
    const DWORD waitOutcome = WaitForSingleObject(processInfo.hProcess, INFINITE);
    const DWORD waitError = (waitOutcome == WAIT_OBJECT_0) ? ERROR_SUCCESS : GetLastError();

    // Comprobar la obtención del código de salida; sin ella no hay resultado fiable.
    DWORD rawExitCode = 0;
    const BOOL gotExitCode = GetExitCodeProcess(processInfo.hProcess, &rawExitCode);
    const DWORD exitCodeError = gotExitCode ? ERROR_SUCCESS : GetLastError();

    stdoutThread.join();
    stderrThread.join();

    CloseHandle(processInfo.hThread);
    CloseHandle(processInfo.hProcess);

    if (waitOutcome != WAIT_OBJECT_0 || !gotExitCode) {
        // Anomalía del sistema: el proceso fue lanzado pero no se pudo confirmar su
        // finalización ni obtener su código de salida. Se conserva lo capturado de stdout.
        const DWORD reportedError =
            (waitOutcome != WAIT_OBJECT_0) ? waitError : exitCodeError;
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError =
            std::system_category().message(static_cast<int>(reportedError));
        result.standardOutput = std::move(stdoutData);
        return result;
    }

    result.launchStatus = ProcessLaunchStatus::Launched;
    result.exitCode = static_cast<int>(rawExitCode);
    result.standardOutput = std::move(stdoutData);
    result.standardError = std::move(stderrData);
    return result;
}

#else  // POSIX (Linux, macOS)

// ---------------------------------------------------------------------------
// Clasificación de errores de lanzamiento (POSIX)
// ---------------------------------------------------------------------------

/**
 * @brief Clasifica un código errno en un estado de lanzamiento POSIX.
 * @param err Valor de errno capturado tras el fallo de execvp().
 * @return ProcessLaunchStatus correspondiente a la causa del fallo.
 */
ProcessLaunchStatus classifyPosixLaunchError(int err) {
    switch (err) {
        case ENOENT:
        case ENOTDIR:
            return ProcessLaunchStatus::ExecutableNotFound;
        default:
            return ProcessLaunchStatus::LaunchFailed;
    }
}

// ---------------------------------------------------------------------------
// Informe de fallo del proceso hijo (dup2 vs execvp)
// ---------------------------------------------------------------------------

/**
 * @brief Etapa del proceso hijo en la que ocurrió un fallo antes del exec.
 *
 * Permite al padre distinguir un fallo de dup2() (siempre clasificado como
 * LaunchFailed, ya que no dice nada sobre la existencia del ejecutable) de un
 * fallo de execvp() (que sí permite detectar EjecutableNotFound vía errno).
 */
enum class ChildFailureStage : int {
    Dup2Failed = 1,  ///< Falló la redirección de los descriptores estándar.
    ExecFailed = 2   ///< Falló la sustitución de la imagen del proceso (execvp).
};

/// Reporte binario que el hijo escribe al padre por el pipe de error de exec.
struct ChildFailureReport {
    ChildFailureStage stage;  ///< Etapa en la que ocurrió el fallo.
    int errorCode;            ///< errno capturado en esa etapa.
};

// ---------------------------------------------------------------------------
// Creación de pipes con CLOEXEC
// ---------------------------------------------------------------------------

/**
 * @brief Crea una pipe y marca ambos extremos con FD_CLOEXEC.
 *
 * Si fcntl falla, se cierran los descriptores recién creados y se preserva el errno
 * original del fallo de fcntl para que el llamador pueda reportarlo.
 *
 * @param fds Arreglo de dos enteros donde se almacenarán los descriptores (read, write).
 * @return 0 en éxito, -1 en fallo (errno preservado).
 */
int createCloexecPipe(int fds[2]) {
    if (pipe(fds) != 0) {
        return -1;
    }
    if (fcntl(fds[0], F_SETFD, FD_CLOEXEC) != 0 || fcntl(fds[1], F_SETFD, FD_CLOEXEC) != 0) {
        // Guardar errno antes de cerrar: close() puede sobrescribirlo.
        const int savedErrno = errno;
        close(fds[0]);
        close(fds[1]);
        fds[0] = -1;
        fds[1] = -1;
        errno = savedErrno;
        return -1;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Lectura de descriptors a string (hilo lector)
// ---------------------------------------------------------------------------

/**
 * @brief Lee un descriptor de archivo de forma bloqueante hasta EOF y acumula los datos en out.
 *
 * Una lectura interrumpida por una señal (EINTR) se reintenta; un error irrecuperable
 * finaliza la captura sin propagar excepciones desde el hilo.
 *
 * @param fd Descriptor heredado por el hijo (extremo de lectura de la pipe).
 * @param out Cadena donde se acumula la salida leída.
 */
void readFdToString(int fd, std::string& out) {
    char buffer[kReadBufferSize];
    for (;;) {
        const ssize_t n = read(fd, buffer, sizeof(buffer));
        if (n == 0) {
            return;  // EOF: el hijo cerró su extremo de escritura.
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;  // Reintentar ante señales.
            }
            return;  // Error irrecuperable: dejar de capturar este stream.
        }
        out.append(buffer, static_cast<std::size_t>(n));
    }
}

// ---------------------------------------------------------------------------
// Implementación principal en POSIX
// ---------------------------------------------------------------------------

ProcessResult runPosixProcess(const std::string& executable,
                              const std::vector<std::string>& arguments) {
    ProcessResult result;

    if (executable.empty()) {
        result.launchStatus = ProcessLaunchStatus::ExecutableNotFound;
        result.standardError = "Executable path is empty.";
        return result;
    }

    // Pipes: stdout, stderr, execError (CLOEXEC), stdin.
    int stdoutPipe[2] = {-1, -1};
    int stderrPipe[2] = {-1, -1};
    int stdinPipe[2] = {-1, -1};
    int execErrPipe[2] = {-1, -1};

    if (createCloexecPipe(stdoutPipe) != 0 ||
        createCloexecPipe(stderrPipe) != 0 ||
        createCloexecPipe(execErrPipe) != 0 ||
        pipe(stdinPipe) != 0) {
        // Guardar errno inmediatamente tras el fallo, antes de cerrar recursos:
        // close() puede modificar errno y enmascarar la causa real.
        const int savedErrno = errno;
        for (int fd : {stdoutPipe[0], stdoutPipe[1], stderrPipe[0], stderrPipe[1],
                        execErrPipe[0], execErrPipe[1], stdinPipe[0], stdinPipe[1]}) {
            if (fd >= 0) {
                close(fd);
            }
        }
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::system_category().message(savedErrno);
        return result;
    }

    // Cerrar el extremo de escritura de stdin en el padre: el hijo recibe EOF inmediato.
    close(stdinPipe[1]);
    stdinPipe[1] = -1;

    // Preparar el arreglo argv para execvp (los punteros apuntan a memoria copiada por fork).
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 2);
    argv.push_back(const_cast<char*>(executable.c_str()));
    for (const auto& arg : arguments) {
        argv.push_back(const_cast<char*>(arg.c_str()));
    }
    argv.push_back(nullptr);

    const pid_t pid = fork();

    if (pid < 0) {
        // Guardar errno inmediatamente, antes de cerrar descriptores.
        const int savedErrno = errno;
        for (int fd : {stdoutPipe[0], stdoutPipe[1], stderrPipe[0], stderrPipe[1],
                        execErrPipe[0], execErrPipe[1], stdinPipe[0]}) {
            if (fd >= 0) {
                close(fd);
            }
        }
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::system_category().message(savedErrno);
        return result;
    }

    if (pid == 0) {
        // --- Proceso hijo ---
        close(stdoutPipe[0]);
        close(stderrPipe[0]);
        close(execErrPipe[0]);

        // Trasladar las pipes a los descriptores estándar. Ante cualquier fallo se
        // reporta la etapa y el errno al padre (dup2 se clasifica siempre como
        // LaunchFailed) y se termina. Nota: dup2 puede devolver 0 cuando el destino es
        // STDIN_FILENO, por lo que la comprobación correcta es "< 0", no "!= 0".
        if (dup2(stdinPipe[0], STDIN_FILENO) < 0 ||
            dup2(stdoutPipe[1], STDOUT_FILENO) < 0 ||
            dup2(stderrPipe[1], STDERR_FILENO) < 0) {
            const int dupErrno = errno;  // Guardar inmediatamente, antes de los close.
            close(stdoutPipe[1]);
            close(stderrPipe[1]);
            close(stdinPipe[0]);
            const ChildFailureReport report{ChildFailureStage::Dup2Failed, dupErrno};
            [[maybe_unused]] const ssize_t ignored = write(execErrPipe[1], &report,
                                                           sizeof(report));
            _exit(127);
        }

        close(stdoutPipe[1]);
        close(stderrPipe[1]);
        close(stdinPipe[0]);

        execvp(executable.c_str(), argv.data());

        // execvp solo regresa si falla. Reportar la etapa y el errno al padre y terminar.
        const int execErrno = errno;  // Guardar inmediatamente.
        const ChildFailureReport report{ChildFailureStage::ExecFailed, execErrno};
        [[maybe_unused]] const ssize_t ignored = write(execErrPipe[1], &report,
                                                       sizeof(report));
        _exit(127);
    }

    // --- Proceso padre ---
    close(stdoutPipe[1]);
    close(stderrPipe[1]);
    close(execErrPipe[1]);
    close(stdinPipe[0]);

    // Hilos lectoras: capturan stdout y stderr en paralelo mientras el proceso corre.
    // La construcción de un std::thread falla lanzando std::system_error; sin manejarlo,
    // un hilo ya creado quedaría joinable y su destructor provocaría std::terminate.
    std::string stdoutData;
    std::string stderrData;
    std::thread stdoutThread;
    std::thread stderrThread;
    try {
        stdoutThread = std::thread([&] { readFdToString(stdoutPipe[0], stdoutData); });
    } catch (const std::system_error& ex) {
        // Ningún hilo leyendo: cerrar los extremos de lectura, terminar el hijo con
        // SIGKILL (no puede ignorarse ni bloquearse, por lo que la espera es acotada)
        // y recoger su estado para no dejar zombies.
        close(stdoutPipe[0]);
        close(stderrPipe[0]);
        close(execErrPipe[0]);
        kill(pid, SIGKILL);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            // Reintentar ante señales.
        }
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::string("Failed to create capture thread: ") + ex.what();
        return result;
    }
    try {
        stderrThread = std::thread([&] { readFdToString(stderrPipe[0], stderrData); });
    } catch (const std::system_error& ex) {
        // El hilo de stdout sigue drenando su pipe: cerrar el extremo de lectura de
        // stderr, terminar el hijo con SIGKILL (espera acotada), unir el hilo activo
        // (recibirá EOF al morir el hijo) y liberar descriptores.
        close(stderrPipe[0]);
        close(execErrPipe[0]);
        kill(pid, SIGKILL);
        int status = 0;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
            // Reintentar ante señales.
        }
        if (stdoutThread.joinable()) {
            stdoutThread.join();
        }
        close(stdoutPipe[0]);
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::string("Failed to create capture thread: ") + ex.what();
        return result;
    }

    // Leer el resultado del intento de dup2/exec del hijo (pipe CLOEXEC: EOF = éxito,
    // ChildFailureReport escrito = fallo en alguna etapa).
    ChildFailureReport failureReport{};
    std::size_t totalRead = 0;
    bool execPipeReadFailed = false;
    int execPipeErrno = 0;
    while (totalRead < sizeof(failureReport)) {
        const ssize_t n = read(execErrPipe[0],
                               reinterpret_cast<char*>(&failureReport) + totalRead,
                               sizeof(failureReport) - totalRead);
        if (n == 0) {
            break;  // EOF: CLOEXEC cerró el pipe tras un exec exitoso.
        }
        if (n < 0) {
            if (errno == EINTR) {
                continue;  // Reintentar ante señales.
            }
            // Error irrecuperable al leer el estado del exec: conservar el errno.
            execPipeErrno = errno;
            execPipeReadFailed = true;
            break;
        }
        totalRead += static_cast<std::size_t>(n);
    }
    close(execErrPipe[0]);

    // Esperar al hijo y recoger su estado para evitar zombies, sin importar el resultado
    // del exec. Se reintenta ante EINTR y se verifica el resultado final.
    int status = 0;
    pid_t waited = -1;
    do {
        waited = waitpid(pid, &status, 0);
    } while (waited < 0 && errno == EINTR);
    const int waitpidErrno = (waited < 0) ? errno : 0;  // Guardar inmediatamente.

    stdoutThread.join();
    stderrThread.join();
    close(stdoutPipe[0]);
    close(stderrPipe[0]);

    if (execPipeReadFailed) {
        // No fue posible determinar si el exec tuvo éxito: reportar el fallo de lectura.
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::system_category().message(execPipeErrno);
        return result;
    }

    if (waited < 0) {
        // El hijo ya no puede ser esperado (por ejemplo, SIGCHLD ignorado): no hay forma
        // confiable de obtener su código de salida.
        result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        result.standardError = std::system_category().message(waitpidErrno);
        return result;
    }

    if (totalRead == sizeof(failureReport)) {
        // Fallo reportado por el hijo: un fallo de dup2 es LaunchFailed sin ambigüedad
        // (no dice nada sobre la existencia del ejecutable); un fallo de execvp se
        // clasifica con el errno correspondiente (ExecutableNotFound o LaunchFailed).
        if (failureReport.stage == ChildFailureStage::Dup2Failed) {
            result.launchStatus = ProcessLaunchStatus::LaunchFailed;
        } else {
            result.launchStatus = classifyPosixLaunchError(failureReport.errorCode);
        }
        result.standardError = std::system_category().message(failureReport.errorCode);
        return result;
    }

    result.launchStatus = ProcessLaunchStatus::Launched;
    if (WIFEXITED(status)) {
        result.exitCode = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        // Convención de shells: código de salida = 128 + número de señal.
        result.exitCode = 128 + WTERMSIG(status);
    }
    result.standardOutput = std::move(stdoutData);
    result.standardError = std::move(stderrData);
    return result;
}

#endif

} // namespace

ProcessResult SystemProcessRunner::run(const std::string& executable,
                                       const std::vector<std::string>& arguments) {
#ifdef _WIN32
    return runWindowsProcess(executable, arguments);
#else
    return runPosixProcess(executable, arguments);
#endif
}

} // namespace tecflix::streaming
