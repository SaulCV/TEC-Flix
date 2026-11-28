#include "streaming/DashResourceStore.hpp"

#include "streaming/UploadValidator.hpp"

#include <array>
#include <algorithm>
#include <fstream>
#include <system_error>
#include <utility>

namespace tecflix::streaming {
namespace {

// El UUID se valida explícitamente como ASCII para no aceptar caracteres que
// dependan de la locale antes de usarlos como componentes de una ruta.
bool isHex(char value) noexcept {
    return (value >= '0' && value <= '9') ||
           (value >= 'a' && value <= 'f') ||
           (value >= 'A' && value <= 'F');
}

bool isWithin(const std::filesystem::path& child,
              const std::filesystem::path& parent) {
    // Comparar componentes evita falsos positivos por prefijos: `storage-x`
    // no pertenece a `storage` aunque comparta los primeros caracteres.
    auto childPart = child.begin();
    auto parentPart = parent.begin();
    for (; parentPart != parent.end(); ++parentPart, ++childPart) {
        if (childPart == child.end() || *childPart != *parentPart) return false;
    }
    return true;
}

DashResourceStatus statusFromError(const std::error_code& error) {
    // La ausencia del recurso o de alguno de sus directorios es 404; los demás
    // errores de E/S se clasifican como indisponibilidad interna.
    if (error == std::errc::no_such_file_or_directory ||
        error == std::errc::not_a_directory)
        return DashResourceStatus::NotFound;
    return DashResourceStatus::Unavailable;
}

} // namespace

DashResourceStore::DashResourceStore(std::filesystem::path storageRoot,
                                     FileOpenProbe fileOpenProbe)
    : m_storageRoot(std::move(storageRoot)),
      m_fileOpenProbe(fileOpenProbe ? std::move(fileOpenProbe)
                                    : [](const std::filesystem::path& path,
                                         std::error_code&) {
                                          std::ifstream input(path, std::ios::binary);
                                          return static_cast<bool>(input);
                                      }) {}

bool DashResourceStore::isValidVideoId(std::string_view videoId) noexcept {
    // UUID v4 canónico: longitud y guiones fijos, hexadecimal, versión 4 y
    // variante RFC 4122 en las posiciones definidas por el formato.
    if (videoId.size() != 36) return false;
    constexpr std::array<std::size_t, 4> hyphens{8, 13, 18, 23};
    for (std::size_t i = 0; i < videoId.size(); ++i) {
        const bool isHyphen = std::find(hyphens.begin(), hyphens.end(), i) != hyphens.end();
        if (isHyphen ? videoId[i] != '-' : !isHex(videoId[i])) return false;
    }
    if (videoId[14] != '4') return false;
    const char variant = videoId[19];
    return variant == '8' || variant == '9' || variant == 'a' || variant == 'A' ||
           variant == 'b' || variant == 'B';
}

bool DashResourceStore::isValidDashFileName(std::string_view fileName) noexcept {
    if (fileName == "manifest.mpd") return true;
    // FFmpeg usa nombres planos init-stream<N>.m4s y
    // chunk-stream<N>-<N>.m4s. La whitelist estructural excluye rutas y otros
    // archivos que pudieran existir junto a los artefactos publicados.
    constexpr std::string_view extension = ".m4s";
    if (fileName.size() <= extension.size() ||
        fileName.substr(fileName.size() - extension.size()) != extension)
        return false;
    const std::string_view stem = fileName.substr(0, fileName.size() - extension.size());
    constexpr std::string_view initPrefix = "init-stream";
    constexpr std::string_view chunkPrefix = "chunk-stream";
    const bool initialization = stem.substr(0, initPrefix.size()) == initPrefix;
    const bool media = stem.substr(0, chunkPrefix.size()) == chunkPrefix;
    if (!initialization && !media) return false;
    const std::string_view suffix = stem.substr(initialization ? initPrefix.size()
                                                                : chunkPrefix.size());
    bool sawSeparator = false;
    bool sawDigitAfterSeparator = false;
    for (const char character : suffix) {
        // Solo los nombres multimedia separan la representación del número de
        // segmento; ambas partes deben contener dígitos ASCII.
        if (character == '-' && media && !sawSeparator && !suffix.empty()) {
            sawSeparator = true;
            continue;
        }
        if (character < '0' || character > '9') return false;
        if (sawSeparator) sawDigitAfterSeparator = true;
    }
    if (initialization) return !suffix.empty();
    return sawSeparator && sawDigitAfterSeparator;
}

DashResourceResult DashResourceStore::resolve(std::string_view userId,
                                               std::string_view videoId,
                                               std::string_view fileName) const {
    // Validar antes de formar rutas impide que separadores o escapes codificados
    // lleguen a std::filesystem como componentes de directorio.
    if (!UploadValidator::isValidUserId(userId) || !isValidVideoId(videoId) ||
        !isValidDashFileName(fileName))
        return {DashResourceStatus::Invalid, {}};

    std::error_code ec;
    const auto root = std::filesystem::canonical(m_storageRoot, ec);
    if (ec) return {statusFromError(ec), {}};
    const auto videoDirectory = std::filesystem::canonical(
        root / std::string(userId) / std::string(videoId), ec);
    if (ec) return {statusFromError(ec), {}};
    const auto expectedVideoDirectory =
        (root / std::string(userId) / std::string(videoId)).lexically_normal();
    // La ruta real debe seguir bajo la raíz y corresponder a los mismos
    // componentes pedidos; así se rechazan alias simbólicos de usuario o video.
    if (!isWithin(videoDirectory, root) || videoDirectory != expectedVideoDirectory)
        return {DashResourceStatus::NotFound, {}};
    const auto dashPath = videoDirectory / "dash";
    const auto dashLinkStatus = std::filesystem::symlink_status(dashPath, ec);
    if (ec) return {statusFromError(ec), {}};
    // No se permite redirigir el subdirectorio de publicación a otra ubicación.
    if (std::filesystem::is_symlink(dashLinkStatus))
        return {DashResourceStatus::NotFound, {}};
    const auto dashDirectory = std::filesystem::canonical(videoDirectory / "dash", ec);
    if (ec) return {statusFromError(ec), {}};
    if (!isWithin(dashDirectory, videoDirectory))
        return {DashResourceStatus::NotFound, {}};
    const auto resource = std::filesystem::canonical(
        dashDirectory / std::string(fileName), ec);
    if (ec) return {statusFromError(ec), {}};
    // canonical() resuelve también enlaces del archivo; se comprueba la
    // pertenencia a dash/ por componentes, no mediante prefijos textuales.
    if (!isWithin(resource, dashDirectory))
        return {DashResourceStatus::NotFound, {}};

    const auto fileStatus = std::filesystem::status(resource, ec);
    if (ec) return {statusFromError(ec), {}};
    // Directorios y otros objetos del sistema de archivos no son recursos DASH.
    if (!std::filesystem::is_regular_file(fileStatus))
        return {DashResourceStatus::NotFound, {}};

    // Crow vuelve a abrir el archivo y lo envía en bloques desde disco, evitando
    // una copia completa en memoria de la aplicación. Este preflight detecta
    // errores previos a las cabeceras, pero no elimina la carrera TOCTOU ni un
    // fallo de lectura durante la transferencia.
    std::error_code openError;
    if (!m_fileOpenProbe(resource, openError))
        return {DashResourceStatus::Unavailable, {}};
    return {DashResourceStatus::Ready, resource};
}

} // namespace tecflix::streaming
