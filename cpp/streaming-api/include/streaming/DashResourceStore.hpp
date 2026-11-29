#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

namespace tecflix::streaming {

enum class DashResourceStatus {
    Ready,
    Invalid,
    NotFound,
    Unavailable
};

struct DashResourceResult {
    DashResourceStatus status{DashResourceStatus::Invalid};
    std::filesystem::path path;
};

/** Resuelve recursos DASH dentro del almacenamiento autorizado. */
class DashResourceStore final {
public:
    using FileOpenProbe = std::function<bool(const std::filesystem::path&, std::error_code&)>;
    explicit DashResourceStore(std::filesystem::path storageRoot,
                               FileOpenProbe fileOpenProbe = {});

    /** Resuelve y preabre un manifiesto o segmento publicado.
     * @param userId Identificador de usuario DIPT-24.
     * @param videoId UUID v4 canónico.
     * @param fileName Nombre DASH simple permitido.
     * @return Estado de resolución y ruta física solo para uso interno.
     */
    [[nodiscard]] DashResourceResult resolve(std::string_view userId,
                                             std::string_view videoId,
                                             std::string_view fileName) const;

    /** @brief Comprueba el UUID v4 canónico recibido en la ruta.
     * @param videoId Identificador candidato.
     * @return true si tiene forma UUID, versión 4 y variante RFC válida.
     */
    [[nodiscard]] static bool isValidVideoId(std::string_view videoId) noexcept;
    /** @brief Acepta solo los nombres establecidos por las plantillas FFmpeg.
     * @param fileName Nombre de manifiesto o segmento, sin directorios.
     * @return true para manifest.mpd, init-stream<N>.m4s o chunk-stream<N>-<N>.m4s.
     */
    [[nodiscard]] static bool isValidDashFileName(std::string_view fileName) noexcept;

private:
    std::filesystem::path m_storageRoot;
    FileOpenProbe m_fileOpenProbe;
};

} // namespace tecflix::streaming
