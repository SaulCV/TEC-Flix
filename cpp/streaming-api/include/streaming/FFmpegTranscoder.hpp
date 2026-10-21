#pragma once

#include "streaming/IProcessRunner.hpp"
#include "streaming/ITranscoder.hpp"

#include <filesystem>

namespace tecflix::streaming {

/**
 * @brief Transcodificador MPEG-DASH que ejecuta FFmpeg como proceso externo.
 *
 * Implementa el contrato ITranscoder utilizando una instancia inyectada de
 * IProcessRunner para invocar FFmpeg sin shells intermedios, lo que separa la lógica
 * de transcodificación de la ejecución de procesos y permite sustituir el runner por
 * dobles de prueba en las pruebas unitarias.
 *
 * La configuración operativa (códecs, duración de segmentos y ruta de FFmpeg) se
 * recibe como parámetro del método transcode(); el runner de procesos se inyecta
 * mediante el constructor y permanece disponible durante toda la vida del objeto.
 *
 * Nota: la estrategia de publicación de archivos (directorio temporal exclusivo de la
 * operación, ausencia de sobrescrituras) se documentará en la implementación cuando
 * se resuelvan los detalles de diseño pendientes.
 */
class FFmpegTranscoder final : public ITranscoder {
public:
    /**
     * @brief Construye un transcodificador que utiliza el runner de procesos dado.
     * @param processRunner Referencia al IProcessRunner encargado de invocar FFmpeg;
     *        debe superar a este objeto durante su vida útil (no se copia ni se posee).
     */
    explicit FFmpegTranscoder(IProcessRunner& processRunner);

    /**
     * @brief Destructor virtual por defecto.
     */
    ~FFmpegTranscoder() override = default;

    FFmpegTranscoder(const FFmpegTranscoder&) = delete;
    FFmpegTranscoder& operator=(const FFmpegTranscoder&) = delete;
    FFmpegTranscoder(FFmpegTranscoder&&) = delete;
    FFmpegTranscoder& operator=(FFmpegTranscoder&&) = delete;

    /**
     * @brief Transcodifica un archivo de video al estándar MPEG-DASH.
     *
     * Valida la existencia del archivo de origen, asegura la creación del directorio
     * de destino, ejecuta FFmpeg mediante el runner inyectado y verifica la integridad
     * del manifiesto generado. Admite videos sin pista de audio. Ante cualquier fallo
     * devuelve un TranscodeResult con el código y mensaje correspondientes, sin lanzar
     * excepciones ni finalizar la aplicación.
     *
     * @param inputPath Ruta al archivo de video de entrada (por ejemplo, formato MP4).
     * @param outputDirectory Directorio donde se generará el manifiesto .mpd y los fragmentos .m4s.
     * @param config Parámetros operativos como códecs, duración de fragmentos y ruta de FFmpeg.
     * @return Objeto TranscodeResult indicando éxito con la ruta del manifiesto, o código de fallo detallado.
     */
    [[nodiscard]] TranscodeResult transcode(
        const std::filesystem::path& inputPath,
        const std::filesystem::path& outputDirectory,
        const TranscodeConfig& config = TranscodeConfig{}
    ) override;

private:
    /// Runner de procesos externos inyectado; no se posee ni se libera en esta clase.
    IProcessRunner& m_processRunner;
};

} // namespace tecflix::streaming
