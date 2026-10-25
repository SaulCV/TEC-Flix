#pragma once

#include "streaming/TranscodeConfig.hpp"
#include "streaming/TranscodeResult.hpp"

#include <filesystem>

namespace tecflix::streaming {

/**
 * @brief Contrato abstracto para el servicio de transcodificación de video a MPEG-DASH.
 *
 * Establece la interfaz pública que consumirán otros componentes o controladores
 * para transformar archivos multimedia de origen en manifiestos y segmentos DASH.
 */
class ITranscoder {
public:
    virtual ~ITranscoder() = default;

    /**
     * @brief Transcodifica un archivo de video al estándar MPEG-DASH.
     *
     * Valida la existencia del archivo de origen, asegura la creación del directorio de
     * destino, ejecuta la conversión y verifica la integridad del manifiesto generado.
     *
     * @param inputPath Ruta al archivo de video de entrada (por ejemplo, formato MP4).
     * @param outputDirectory Directorio donde se generará el manifiesto .mpd y los fragmentos .m4s.
     * @param config Parámetros operativos como códecs, duración de fragmentos y ruta de FFmpeg.
     * @return Objeto TranscodeResult indicando éxito con la ruta del manifiesto, o código de fallo detallado.
     */
    [[nodiscard]] virtual TranscodeResult transcode(
        const std::filesystem::path& inputPath,
        const std::filesystem::path& outputDirectory,
        const TranscodeConfig& config = TranscodeConfig{}
    ) = 0;
};

} // namespace tecflix::streaming
