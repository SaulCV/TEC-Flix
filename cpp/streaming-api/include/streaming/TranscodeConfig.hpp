#pragma once

#include <chrono>
#include <string>
#include <utility>

namespace tecflix::streaming {

/**
 * @brief Encapsula los parámetros de configuración para la transcodificación a MPEG-DASH.
 *
 * Define la duración objetivo de los segmentos y los códecs a emplear por FFmpeg,
 * evitando el uso de valores mágicos en la lógica de procesamiento.
 */
class TranscodeConfig {
public:
    /**
     * @brief Construye una configuración con valores predeterminados o personalizados.
     * @param segmentDuration Duración objetivo de cada fragmento DASH (por defecto 4 segundos).
     * @param videoCodec Nombre del códec de video para FFmpeg (por defecto "libx264").
     * @param audioCodec Nombre del códec de audio para FFmpeg (por defecto "aac").
     * @param ffmpegPath Ruta personalizada al binario de FFmpeg. Si está vacía, se resolverá
     *                   mediante la variable de entorno FFMPEG_PATH o el PATH del sistema.
     */
    explicit TranscodeConfig(
        std::chrono::seconds segmentDuration = std::chrono::seconds(4),
        std::string videoCodec = "libx264",
        std::string audioCodec = "aac",
        std::string ffmpegPath = ""
    )
        : m_segmentDuration(segmentDuration)
        , m_videoCodec(std::move(videoCodec))
        , m_audioCodec(std::move(audioCodec))
        , m_ffmpegPath(std::move(ffmpegPath))
    {
    }

    /**
     * @brief Obtiene la duración configurada para los segmentos MPEG-DASH.
     * @return Duración del segmento como std::chrono::seconds.
     */
    [[nodiscard]] std::chrono::seconds getSegmentDuration() const noexcept {
        return m_segmentDuration;
    }

    /**
     * @brief Obtiene el códec de video configurado.
     * @return Cadena con el identificador del códec de video para FFmpeg.
     */
    [[nodiscard]] const std::string& getVideoCodec() const noexcept {
        return m_videoCodec;
    }

    /**
     * @brief Obtiene el códec de audio configurado.
     * @return Cadena con el identificador del códec de audio para FFmpeg.
     */
    [[nodiscard]] const std::string& getAudioCodec() const noexcept {
        return m_audioCodec;
    }

    /**
     * @brief Obtiene la ruta configurada para el ejecutable de FFmpeg.
     * @return Ruta al binario o cadena vacía si debe resolverse en el entorno.
     */
    [[nodiscard]] const std::string& getFFmpegPath() const noexcept {
        return m_ffmpegPath;
    }

private:
    std::chrono::seconds m_segmentDuration;
    std::string m_videoCodec;
    std::string m_audioCodec;
    std::string m_ffmpegPath;
};

} // namespace tecflix::streaming
