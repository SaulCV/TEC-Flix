/**
 * @file FFmpegTranscoderTest.cpp
 * @brief Pruebas de FFmpegTranscoder con un FakeProcessRunner (sin FFmpeg instalado).
 *
 * Un doble de proceso programado sustituye a FFmpeg: la sonda y la transcodificación
 * devuelven resultados guionizados y la llamada de transcodificación escribe el
 * manifiesto .mpd (válido o inválido) dentro del directorio temporal que la lógica
 * bajo prueba le indique. Cubre éxito y publicación, entradas inválidas, ausencia de
 * FFmpeg, fallos de proceso, manifiestos faltantes/inválidos, destinos preexistentes
 * (vacíos y no vacíos), limpieza del staging, duración de segmentos inválida,
 * construcción de argumentos con audio opcional y fallo de publicación por destino
 * reclamado concurrentemente (sin sobrescritura de datos ajenos).
 *
 * Incluye además una prueba de integración opcional con FFmpeg real que se omite
 * con GTEST_SKIP() cuando el binario no está disponible en el entorno.
 */

#include "streaming/FFmpegTranscoder.hpp"
#include "streaming/SystemProcessRunner.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <system_error>
#include <vector>

#include <gtest/gtest.h>

namespace tecflix::streaming {

namespace {

/// Nombre del ejecutable FFmpeg que la configuración de las pruebas unitarias declara.
constexpr const char* kTestFfmpegExecutable = "fake-ffmpeg-test-binary";

/// Nombre del segmento simulado que el doble escribe junto al manifiesto.
constexpr const char* kFakeSegmentFileName = "track0_0.m4s";

/// Manifiesto MPEG-DASH mínimo que satisface la validación de FFmpegTranscoder.
constexpr const char* kValidManifestContent =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\">\n"
    "  <Period id=\"0\"/>\n"
    "</MPD>\n";

/// Contenido deliberadamente no relacionado con DASH (falla la validación del .mpd).
constexpr const char* kGarbageManifestContent = "<html><body>esto no es un MPD</body></html>";

// ---------------------------------------------------------------------------
// Utilidades de archivos y argumentos
// ---------------------------------------------------------------------------

/**
 * @brief Escribe un archivo con el contenido dado en modo binario.
 * @param path Ruta completa del archivo a crear o sobrescribir.
 * @param content Bytes a escribir.
 * @return true si la escritura finalizó sin errores.
 */
bool writeFile(const std::filesystem::path& path, const std::string& content) {
    std::ofstream stream(path, std::ios::binary | std::ios::trunc);
    if (!stream.is_open()) {
        return false;
    }
    stream.write(content.data(), static_cast<std::streamsize>(content.size()));
    return stream.good();
}

/**
 * @brief Lee un archivo completo como cadena de bytes.
 * @param path Ruta del archivo a leer.
 * @return Contenido del archivo; cadena vacía si no se pudo abrir.
 */
std::string readFile(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary);
    if (!stream.is_open()) {
        return {};
    }
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    return buffer.str();
}

/**
 * @brief Indica si la lista de argumentos contiene exactamente el valor dado.
 * @param arguments Argumentos capturados por el doble.
 * @param value Argumento buscado.
 * @return true si el argumento está presente.
 */
bool hasArg(const std::vector<std::string>& arguments, const std::string& value) {
    return std::find(arguments.begin(), arguments.end(), value) != arguments.end();
}

/**
 * @brief Indica si los argumentos contienen la pareja contigua (first, second).
 * @param arguments Argumentos capturados por el doble.
 * @param first Primer elemento de la pareja.
 * @param second Segundo elemento inmediatamente posterior.
 * @return true si la pareja aparece consecutiva.
 */
bool hasArgPair(const std::vector<std::string>& arguments,
                const std::string& first,
                const std::string& second) {
    for (std::size_t index = 0; index + 1 < arguments.size(); ++index) {
        if (arguments[index] == first && arguments[index + 1] == second) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Construye el resultado de un proceso que finalizó con éxito.
 * @return ProcessResult con Launched y código de salida 0.
 */
ProcessResult processSuccess() {
    ProcessResult result;
    result.launchStatus = ProcessLaunchStatus::Launched;
    result.exitCode = 0;
    return result;
}

/**
 * @brief Construye el resultado de un proceso iniciado que terminó con error.
 * @param exitCode Código de salida distinto de cero.
 * @param standardError Stderr simulado para diagnóstico.
 * @return ProcessResult con Launched y el código de salida dado.
 */
ProcessResult processFailure(int exitCode, std::string standardError) {
    ProcessResult result;
    result.launchStatus = ProcessLaunchStatus::Launched;
    result.exitCode = exitCode;
    result.standardError = std::move(standardError);
    return result;
}

/**
 * @brief Construye el resultado de un proceso que ni siquiera pudo iniciarse.
 * @param status Estado de lanzamiento (ExecutableNotFound o LaunchFailed).
 * @param standardError Mensaje de diagnóstico simulado.
 * @return ProcessResult con el estado de lanzamiento indicado.
 */
ProcessResult launchFailure(ProcessLaunchStatus status, std::string standardError) {
    ProcessResult result;
    result.launchStatus = status;
    result.standardError = std::move(standardError);
    return result;
}

// ---------------------------------------------------------------------------
// Doble de proceso para FFmpeg
// ---------------------------------------------------------------------------

/**
 * @brief Sustituto de IProcessRunner que devuelve resultados guionizados.
 *
 * Registra cada invocación (ejecutable y argumentos) para poder verificar la
 * construcción de las líneas de comandos de la sonda y de la transcodificación. La
 * llamada de transcodificación escribe un manifiesto en la ruta que FFmpegTranscoder
 * indicó como última posición de argumentos, reproduciento así el comportamiento del
 * muxer DASH sin necesitar FFmpeg instalado. Si se agotan los resultados guionizados,
 * el doble devuelve un código de salida llamativo para que ninguna prueba pueda
 * pasar de forma silenciosa con menos invocaciones de las previstas.
 */
class FakeProcessRunner final : public IProcessRunner {
public:
    /// Qué archivo de manifiesto produce el doble al recibir la transcodificación.
    enum class ManifestBehavior {
        ValidDash, ///< Escribe un manifiesto MPEG-DASH válido más un segmento simulado.
        Missing,   ///< No escribe ningún manifiesto.
        Garbage    ///< Escribe contenido que no es un manifiesto DASH.
    };

    /// Registro de una invocación capturada por el doble.
    struct Call {
        std::string executable;              ///< Ejecutable recibido.
        std::vector<std::string> arguments;  ///< Argumentos recibidos.
    };

    /**
     * @brief Ejecuta la lógica del doble: registra, escribe manifiesto y responde.
     * @param executable Ejecutable reportado por FFmpegTranscoder.
     * @param arguments Argumentos reportados por FFmpegTranscoder.
     * @return Siguiente ProcessResult guionizado (o fallo ruidoso si se agotaron).
     */
    ProcessResult run(const std::string& executable,
                      const std::vector<std::string>& arguments) override {
        m_calls.push_back(Call{executable, arguments});

        if (isTranscodeCall(arguments)) {
            applyManifestBehavior(arguments);
        }
        if (m_onCall) {
            m_onCall(m_calls.back());
        }

        if (m_scripted.empty()) {
            // Más invocaciones que resultados programados: fallo explícito, nunca éxito.
            return processFailure(
                64, "FakeProcessRunner: no scripted result left for this invocation.");
        }
        ProcessResult next = m_scripted.front();
        m_scripted.pop_front();
        return next;
    }

    /// Añade el resultado que corresponderá a la siguiente invocación.
    void enqueue(ProcessResult result) {
        m_scripted.push_back(std::move(result));
    }

    /// Indica qué manifiesto debe escribirse en la llamada de transcodificación.
    void setManifestBehavior(ManifestBehavior behavior) {
        m_manifestBehavior = behavior;
    }

    /// Registra un callback invocado con cada llamada (efectos secundarios de prueba).
    void setOnCall(std::function<void(const Call&)> callback) {
        m_onCall = std::move(callback);
    }

    /// Devuelve todas las invocaciones registradas hasta el momento.
    [[nodiscard]] const std::vector<Call>& calls() const noexcept {
        return m_calls;
    }

    /// Reconoce la llamada de sonda preliminar de la entrada.
    [[nodiscard]] static bool isProbeCall(const std::vector<std::string>& arguments) {
        return hasArg(arguments, "-xerror");
    }

    /// Reconoce la llamada de transcodificación MPEG-DASH.
    [[nodiscard]] static bool isTranscodeCall(const std::vector<std::string>& arguments) {
        return hasArg(arguments, "-use_template");
    }

private:
    /**
     * @brief Escribe el manifiesto (y segmento simulado) según el comportamiento fijado.
     * @param arguments Argumentos de la llamada de transcodificación; el último es el
     *        camino completo del .mpd dentro del directorio temporal.
     */
    void applyManifestBehavior(const std::vector<std::string>& arguments) {
        if (arguments.empty()) {
            return;
        }
        const std::filesystem::path manifestPath(arguments.back());
        switch (m_manifestBehavior) {
            case ManifestBehavior::ValidDash:
                static_cast<void>(writeFile(manifestPath, kValidManifestContent));
                static_cast<void>(writeFile(manifestPath.parent_path() / kFakeSegmentFileName,
                                            "datos-simulados-del-segmento"));
                break;
            case ManifestBehavior::Missing:
                break;
            case ManifestBehavior::Garbage:
                static_cast<void>(writeFile(manifestPath, kGarbageManifestContent));
                break;
        }
    }

    std::deque<ProcessResult> m_scripted;                ///< Resultados por orden de uso.
    std::vector<Call> m_calls;                           ///< Invocaciones registradas.
    ManifestBehavior m_manifestBehavior{ManifestBehavior::Missing}; ///< Comportamiento actual.
    std::function<void(const Call&)> m_onCall;           ///< Callback de efectos de prueba.
};

// ---------------------------------------------------------------------------
// Espacio de trabajo temporal común a las pruebas
// ---------------------------------------------------------------------------

/**
 * @brief Fixture que crea un directorio temporal exclusivo por prueba.
 *
 * El directorio contiene un archivo de entrada falso y sirve como padre del directorio
 * de destino, de modo que los directorios staging temporales de FFmpegTranscoder
 * nacen aquí y pueden comprobarse sus restos tras cada ejecución. Todo se elimina en
 * TearDown con sobrecargas sin excepciones.
 */
class FFmpegTranscoderTest : public ::testing::Test {
protected:
    void SetUp() override {
        const std::string stamp = std::to_string(
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
        bool created = false;
        for (int attempt = 0; attempt < 8 && !created; ++attempt) {
            m_root = std::filesystem::temp_directory_path() /
                     ("tecflix-dipt19-" + stamp + "-" + std::to_string(attempt));
            std::error_code ec;
            created = std::filesystem::create_directory(m_root, ec);
            if (ec) {
                created = false;
            }
        }
        ASSERT_TRUE(created) << "No se pudo crear el directorio temporal de pruebas.";
        m_input = m_root / "input.mp4";
        ASSERT_TRUE(writeFile(m_input, "datos-falsos-de-video-para-la-sonda"));
        m_output = m_root / "out";
    }

    void TearDown() override {
        std::error_code ignored;
        std::filesystem::remove_all(m_root, ignored);
    }

    /// Configuración por defecto con ruta de FFmpeg determinista para el doble.
    [[nodiscard]] TranscodeConfig defaultConfig() const {
        return TranscodeConfig{std::chrono::seconds{4}, "libx264", "aac",
                               kTestFfmpegExecutable};
    }

    /// Nombres de las entradas del directorio temporal, ordenados alfabéticamente.
    [[nodiscard]] std::vector<std::string> entryNames() const {
        std::vector<std::string> names;
        std::error_code ec;
        const std::filesystem::directory_iterator end;
        for (std::filesystem::directory_iterator it(m_root, ec);
             !ec && it != end;
             it.increment(ec)) {
            names.push_back(it->path().filename().string());
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    /// Directorios staging que quedaron como restos en el espacio de trabajo.
    [[nodiscard]] std::vector<std::filesystem::path> stagingLeftovers() const {
        std::vector<std::filesystem::path> leftovers;
        std::error_code ec;
        const std::filesystem::directory_iterator end;
        for (std::filesystem::directory_iterator it(m_root, ec);
             !ec && it != end;
             it.increment(ec)) {
            if (it->path().filename().string().find(".staging-") != std::string::npos) {
                leftovers.push_back(it->path());
            }
        }
        return leftovers;
    }

    std::filesystem::path m_root;  ///< Directorio temporal exclusivo de la prueba.
    std::filesystem::path m_input; ///< Archivo de entrada falso dentro de m_root.
    std::filesystem::path m_output;///< Directorio de destino aún inexistente.
};

} // namespace

// ---------------------------------------------------------------------------
// 1. Transcodificación exitosa y publicación del manifiesto
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, TranscodeExitosoPublicaManifiestoYSegmentosEnElDestino) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::ValidDash);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    ASSERT_TRUE(result.isSuccess()) << result.getErrorMessage();
    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::None);
    EXPECT_EQ(result.getManifestPath(), m_output / "manifest.mpd");
    ASSERT_TRUE(std::filesystem::is_regular_file(m_output / "manifest.mpd"));
    EXPECT_NE(readFile(m_output / "manifest.mpd").find("<MPD"), std::string::npos);
    // La publicación mueve el directorio íntegro: el segmento viaja con el manifiesto.
    ASSERT_TRUE(std::filesystem::is_regular_file(m_output / kFakeSegmentFileName));
    EXPECT_TRUE(stagingLeftovers().empty());
    EXPECT_EQ(fake.calls().size(), 2u);
}

// ---------------------------------------------------------------------------
// 2. Archivo de entrada inexistente o inválido
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, EntradaInexistenteNoInvocaFfmpeg) {
    FakeProcessRunner fake; // Sin resultados guionizados: invocar FFmpeg fallaría.
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result =
        transcoder.transcode(m_root / "no-existe.mp4", m_output, defaultConfig());

    EXPECT_FALSE(result.isSuccess());
    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::InputNotFound);
    EXPECT_TRUE(fake.calls().empty());
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

TEST_F(FFmpegTranscoderTest, EntradaQueNoEsArchivoRegularNoInvocaFfmpeg) {
    FakeProcessRunner fake;
    FFmpegTranscoder transcoder(fake);
    const std::filesystem::path directoryInput = m_root / "carpeta";
    ASSERT_TRUE(std::filesystem::create_directory(directoryInput));

    const TranscodeResult result = transcoder.transcode(directoryInput, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::InputNotFound);
    EXPECT_NE(result.getErrorMessage().find("not a regular file"), std::string::npos);
    EXPECT_TRUE(fake.calls().empty());
}

TEST_F(FFmpegTranscoderTest, SondaConMarcadoresDeContenidoInvalidoDevuelveInvalidInputFile) {
    FakeProcessRunner fake;
    // La sonda arranca pero los demultiplexores reportan que el contenido no se lee.
    fake.enqueue(processFailure(
        1, "input.mp4: invalid data found when processing input"));
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::InvalidInputFile);
    EXPECT_EQ(fake.calls().size(), 1u); // Solo la sonda; jamás se transcodifica.
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

// ---------------------------------------------------------------------------
// 3. FFmpeg no disponible
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, FFmpegNoDisponibleEnLaSondaDevuelveFFmpegNotFound) {
    FakeProcessRunner fake;
    fake.enqueue(launchFailure(ProcessLaunchStatus::ExecutableNotFound,
                               "executable not found"));
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::FFmpegNotFound);
    EXPECT_EQ(fake.calls().size(), 1u);
    EXPECT_FALSE(std::filesystem::exists(m_output));
}

TEST_F(FFmpegTranscoderTest, FFmpegNoDisponibleEnLaTranscodificacionDevuelveFFmpegNotFound) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess()); // La sonda sí corre...
    fake.enqueue(launchFailure(ProcessLaunchStatus::LaunchFailed,
                               "launch denied by the operating system"));
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::FFmpegNotFound);
    EXPECT_EQ(fake.calls().size(), 2u);
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty()); // El staging creado ya fue retirado.
}

// ---------------------------------------------------------------------------
// 4. Fallo del proceso de transcodificación
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, FalloDelProcesoDeTranscodificacionDevuelveProcessExecutionFailed) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processFailure(1, "Conversion failed!"));
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::ProcessExecutionFailed);
    EXPECT_NE(result.getErrorMessage().find("Conversion failed!"), std::string::npos);
    EXPECT_EQ(fake.calls().size(), 2u);
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

// ---------------------------------------------------------------------------
// 5. Manifiesto faltante o inválido
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, ManifiestoFaltanteDevuelveOutputManifestMissing) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::Missing);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::OutputManifestMissing);
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

TEST_F(FFmpegTranscoderTest, ManifiestoInvalidoDevuelveOutputManifestMissing) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::Garbage);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::OutputManifestMissing);
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

// ---------------------------------------------------------------------------
// 6. Directorio de destino existente, vacío y no vacío
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, DestinoExistenteVacioDevuelveStorageErrorSinInvocarFfmpeg) {
    FakeProcessRunner fake; // Sin resultados guionizados: ninguna invocación esperada.
    FFmpegTranscoder transcoder(fake);
    ASSERT_TRUE(std::filesystem::create_directories(m_output));

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::StorageError);
    EXPECT_NE(result.getErrorMessage().find("already exists"), std::string::npos);
    EXPECT_TRUE(fake.calls().empty()); // Fallo temprano, antes de tocar FFmpeg.
    ASSERT_TRUE(std::filesystem::is_directory(m_output));
    std::error_code ec;
    EXPECT_EQ(std::distance(std::filesystem::directory_iterator(m_output, ec),
                            std::filesystem::directory_iterator{}),
              0);
    EXPECT_FALSE(ec);
}

TEST_F(FFmpegTranscoderTest, DestinoExistenteNoVacioConservaSusDatosSinInvocarFfmpeg) {
    FakeProcessRunner fake;
    FFmpegTranscoder transcoder(fake);
    ASSERT_TRUE(std::filesystem::create_directories(m_output));
    const std::filesystem::path precious = m_output / "keep.txt";
    ASSERT_TRUE(writeFile(precious, "dato-ajeno-que-no-se-sobrescribe"));

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::StorageError);
    EXPECT_TRUE(fake.calls().empty());
    ASSERT_TRUE(std::filesystem::is_regular_file(precious));
    EXPECT_EQ(readFile(precious), "dato-ajeno-que-no-se-sobrescribe");
    EXPECT_FALSE(std::filesystem::exists(m_output / "manifest.mpd"));
    EXPECT_TRUE(stagingLeftovers().empty());
}

// ---------------------------------------------------------------------------
// 7. Limpieza del staging cuando ocurre un error
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, ErrorTardioDejaSinRestosDeStagingEnElDirectorioTemporal) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::Garbage);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    ASSERT_EQ(result.getErrorCode(), TranscodeErrorCode::OutputManifestMissing);
    // El staging existió (se creó antes de transcodificar) y el guardián RAII lo
    // retiró al fallar: no queda ningún hijo temporal y solo sobrevive la entrada.
    EXPECT_TRUE(stagingLeftovers().empty());
    EXPECT_EQ(entryNames(), std::vector<std::string>{"input.mp4"});
}

// ---------------------------------------------------------------------------
// 8. Duración de segmentos inválida
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, DuracionDeSegmentoNoPositivaNoInvocaFfmpeg) {
    FakeProcessRunner fake; // Sin resultados: FFmpeg no debe ser invocado.
    FFmpegTranscoder transcoder(fake);
    const TranscodeConfig invalid{std::chrono::seconds{0}, "libx264", "aac",
                                  kTestFfmpegExecutable};

    const TranscodeResult result = transcoder.transcode(m_input, m_output, invalid);

    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::ProcessExecutionFailed);
    EXPECT_NE(result.getErrorMessage().find("greater than zero"), std::string::npos);
    EXPECT_TRUE(fake.calls().empty());
    EXPECT_FALSE(std::filesystem::exists(m_output));
    EXPECT_TRUE(stagingLeftovers().empty());
}

// ---------------------------------------------------------------------------
// 9. Correcta construcción de argumentos, incluido audio opcional
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, ArgumentosDeLaSondaSonLosEsperados) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::ValidDash);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());
    ASSERT_TRUE(result.isSuccess()) << result.getErrorMessage();
    ASSERT_GE(fake.calls().size(), 1u);

    const FakeProcessRunner::Call& probe = fake.calls().at(0);
    EXPECT_TRUE(FakeProcessRunner::isProbeCall(probe.arguments));
    EXPECT_EQ(probe.executable, kTestFfmpegExecutable);
    EXPECT_TRUE(hasArg(probe.arguments, "-hide_banner"));
    EXPECT_TRUE(hasArg(probe.arguments, "-nostdin"));
    EXPECT_TRUE(hasArg(probe.arguments, "-xerror"));
    EXPECT_TRUE(hasArgPair(probe.arguments, "-v", "error"));
    EXPECT_TRUE(hasArgPair(probe.arguments, "-i", m_input.string()));
    EXPECT_TRUE(hasArgPair(probe.arguments, "-t", "1"));
    EXPECT_TRUE(hasArgPair(probe.arguments, "-f", "null"));
    EXPECT_TRUE(hasArg(probe.arguments, "-"));
    EXPECT_FALSE(hasArg(probe.arguments, "-use_template")); // No es la transcodificación.
}

TEST_F(FFmpegTranscoderTest, ArgumentosDeTranscodificacionIncluyenAudioOpcional) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::ValidDash);
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());
    ASSERT_TRUE(result.isSuccess()) << result.getErrorMessage();
    ASSERT_GE(fake.calls().size(), 2u);

    const FakeProcessRunner::Call& conversion = fake.calls().at(1);
    EXPECT_TRUE(FakeProcessRunner::isTranscodeCall(conversion.arguments));
    EXPECT_EQ(conversion.executable, kTestFfmpegExecutable);
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-map", "0:v:0"));
    // Audio opcional: el '?' permite videos sin pista de audio (regla 3).
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-map", "0:a:0?"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-c:v", "libx264"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-c:a", "aac"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-f", "dash"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-seg_duration", "4"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-use_template", "1"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-use_timeline", "1"));
    ASSERT_FALSE(conversion.arguments.empty());
    const std::filesystem::path manifestArgument = conversion.arguments.back();
    // El nombre del manifiesto dentro del directorio de la operación es manifest.mpd.
    EXPECT_EQ(manifestArgument.filename().string(), "manifest.mpd");
    // El manifiesto se genera dentro de un directorio staging temporal de la operación.
    const std::filesystem::path stagingDirectory = manifestArgument.parent_path();
    EXPECT_NE(stagingDirectory.filename().string().find(".staging-"), std::string::npos);
    // El staging pertenece al directorio padre esperado (m_root) y es hermano del
    // destino final: nunca es el propio directorio de salida ni un ruta ajena.
    EXPECT_EQ(stagingDirectory.parent_path(), m_root);
    EXPECT_NE(stagingDirectory, m_output);
}

TEST_F(FFmpegTranscoderTest, ConfiguracionPersonalizadaSeReflejaEnLosArgumentos) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::ValidDash);
    FFmpegTranscoder transcoder(fake);
    const TranscodeConfig custom{std::chrono::seconds{7}, "mpeg4", "libopus",
                                 "custom-ffmpeg-binary"};

    const TranscodeResult result = transcoder.transcode(m_input, m_output, custom);
    ASSERT_TRUE(result.isSuccess()) << result.getErrorMessage();
    ASSERT_GE(fake.calls().size(), 2u);

    const FakeProcessRunner::Call& conversion = fake.calls().at(1);
    EXPECT_EQ(conversion.executable, "custom-ffmpeg-binary");
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-c:v", "mpeg4"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-c:a", "libopus"));
    EXPECT_TRUE(hasArgPair(conversion.arguments, "-seg_duration", "7"));
}

// ---------------------------------------------------------------------------
// 10. Fallo de publicación sin sobrescribir datos existentes
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, DestinoReclamadoDuranteLaOperacionNoSeSobrescribe) {
    FakeProcessRunner fake;
    fake.enqueue(processSuccess());
    fake.enqueue(processSuccess());
    fake.setManifestBehavior(FakeProcessRunner::ManifestBehavior::ValidDash);
    // Simula a otro proceso que reclama el directorio de destino mientras esta
    // operación todavía transcodifica (la comprobación temprana ya pasó).
    fake.setOnCall([&](const FakeProcessRunner::Call& call) {
        if (FakeProcessRunner::isTranscodeCall(call.arguments)) {
            std::error_code ignored;
            std::filesystem::create_directories(m_output, ignored);
            static_cast<void>(writeFile(m_output / "keep.txt", "contenido-ajeno-intacto"));
        }
    });
    FFmpegTranscoder transcoder(fake);

    const TranscodeResult result = transcoder.transcode(m_input, m_output, defaultConfig());

    EXPECT_FALSE(result.isSuccess());
    EXPECT_EQ(result.getErrorCode(), TranscodeErrorCode::StorageError);
    // La exclusividad del movimiento detecta el destino ocupado sin tocarlo.
    EXPECT_NE(result.getErrorMessage().find("already exists"), std::string::npos);
    ASSERT_TRUE(std::filesystem::is_regular_file(m_output / "keep.txt"));
    EXPECT_EQ(readFile(m_output / "keep.txt"), "contenido-ajeno-intacto");
    EXPECT_FALSE(std::filesystem::exists(m_output / "manifest.mpd"));
    EXPECT_TRUE(stagingLeftovers().empty()); // Temporales propios retirados.
}

// ---------------------------------------------------------------------------
// Prueba de integración opcional con FFmpeg real
// ---------------------------------------------------------------------------

TEST_F(FFmpegTranscoderTest, IntegracionConFfmpegRealGeneraManifiestoYSegmentos) {
    const char* environmentPath = std::getenv("FFMPEG_PATH");
    const std::string ffmpegPath =
        (environmentPath != nullptr && environmentPath[0] != '\0')
            ? std::string(environmentPath)
            : std::string("ffmpeg");

    SystemProcessRunner realRunner;
    const ProcessResult version = realRunner.run(ffmpegPath, {"-version"});
    if (version.launchStatus != ProcessLaunchStatus::Launched) {
        GTEST_SKIP() << "FFmpeg no está disponible en este entorno ("
                     << ffmpegPath << "); se omite la prueba de integración.";
    }

    // Genera un video sintético muy pequeño con el filtro lavfi "testsrc".
    const std::filesystem::path generatedInput = m_root / "generated.mp4";
    const ProcessResult generated = realRunner.run(
        ffmpegPath,
        {"-hide_banner", "-v", "error", "-nostdin", "-y",
         "-f", "lavfi", "-i", "testsrc=duration=2:size=320x240:rate=10",
         "-pix_fmt", "yuv420p", generatedInput.string()});
    if (!generated.hasExitedSuccessfully()) {
        GTEST_SKIP() << "FFmpeg está instalado pero no pudo generar el video de prueba: "
                     << generated.standardError;
    }
    ASSERT_TRUE(std::filesystem::is_regular_file(generatedInput));

    FFmpegTranscoder transcoder(realRunner);
    const TranscodeConfig config{std::chrono::seconds{1}, "libx264", "aac", ffmpegPath};
    const TranscodeResult result = transcoder.transcode(generatedInput, m_output, config);

    ASSERT_TRUE(result.isSuccess()) << result.getErrorMessage();
    EXPECT_EQ(result.getManifestPath(), m_output / "manifest.mpd");
    ASSERT_TRUE(std::filesystem::is_regular_file(m_output / "manifest.mpd"));
    EXPECT_NE(readFile(m_output / "manifest.mpd").find("urn:mpeg:dash:schema:mpd"),
              std::string::npos);

    // Los fragmentos DASH (.m4s) acompañan al manifiesto publicado.
    int segmentCount = 0;
    std::error_code ec;
    const std::filesystem::directory_iterator end;
    for (std::filesystem::directory_iterator it(m_output, ec);
         !ec && it != end;
         it.increment(ec)) {
        if (it->path().extension() == ".m4s") {
            ++segmentCount;
        }
    }
    EXPECT_GE(segmentCount, 1) << "Se esperaba al menos un segmento .m4s publicado.";
    EXPECT_TRUE(stagingLeftovers().empty());
}

} // namespace tecflix::streaming
