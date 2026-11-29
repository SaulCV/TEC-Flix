# Biblioteca estática con la lógica del módulo de Streaming (DIPT-19).
# Contiene las clases implementadas hasta la fecha (p. ej. SystemProcessRunner) y se
# enlaza tanto con el ejecutable streaming-api como con las futuras pruebas unitarias.
add_library(streaming-core STATIC
    src/SystemProcessRunner.cpp
    src/FFmpegTranscoder.cpp
    src/AsioQuotaClient.cpp
    src/UploadConfig.cpp
    src/UploadValidator.cpp
    src/StagingPublisher.cpp
    src/VideoStorage.cpp
    src/UploadService.cpp
    src/DashResourceStore.cpp
)

# C++20 en el objetivo de biblioteca (PUBLIC para propagarlo a quien lo enlace).
target_compile_features(streaming-core PUBLIC cxx_std_20)

# Crow y Asio ya son dependencias de users-api; reutiliza las descargas del árbol
# principal y permite configurar este módulo sin depender del orden de subdirectorios.
include(FetchContent)
if(NOT DEFINED asio_SOURCE_DIR)
    FetchContent_Declare(
        asio
        GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
        GIT_TAG asio-1-30-2
    )
    FetchContent_MakeAvailable(asio)
endif()
set(ASIO_INCLUDE_DIR "${asio_SOURCE_DIR}/asio/include" CACHE PATH "Ruta de Asio")
if(NOT DEFINED crow_SOURCE_DIR)
    set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        crow
        GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
        GIT_TAG v1.2.0
    )
    FetchContent_MakeAvailable(crow)
endif()

# Crow v1.2.0 omits 411 from its response status-line table and silently turns
# that response into 500. Keep the compatibility change in a private generated
# include overlay; never edit the shared FetchContent source tree.
set(_crow_http_connection "${crow_SOURCE_DIR}/include/crow/http_connection.h")
set(_crow_main_header "${crow_SOURCE_DIR}/include/crow.h")
set(_crow_compat_include "${CMAKE_CURRENT_BINARY_DIR}/crow-compat/include")
file(READ "${_crow_http_connection}" _crow_http_connection_contents)
file(READ "${_crow_main_header}" _crow_main_header_contents)
set(_crow_411_entry [=[{411, "HTTP/1.1 411 Length Required\r\n"},]=])
string(FIND "${_crow_http_connection_contents}" "${_crow_411_entry}" _crow_411_position)
if(_crow_411_position EQUAL -1)
    set(_crow_410_entry [=[{status::GONE, "HTTP/1.1 410 Gone\r\n"},]=])
    string(FIND "${_crow_http_connection_contents}" "${_crow_410_entry}" _crow_410_position)
    if(_crow_410_position EQUAL -1)
        message(FATAL_ERROR "Crow response status table changed; cannot add required HTTP 411 support")
    endif()
    string(REPLACE "${_crow_410_entry}"
                   "${_crow_410_entry}\n              ${_crow_411_entry}"
                   _crow_http_connection_contents
                   "${_crow_http_connection_contents}")
endif()
file(MAKE_DIRECTORY "${_crow_compat_include}/crow")
file(WRITE "${_crow_compat_include}/crow.h" "${_crow_main_header_contents}")
file(WRITE "${_crow_compat_include}/crow/http_connection.h"
     "${_crow_http_connection_contents}")

# Los encabezados del módulo se exponen como directorio público de inclusión.
target_include_directories(streaming-core BEFORE PUBLIC
    "${_crow_compat_include}"
)
target_include_directories(streaming-core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${asio_SOURCE_DIR}/asio/include
    ${crow_SOURCE_DIR}/include
)

# std::thread requiere enlazar los threads del sistema (p. ej. -pthread en Linux).
find_package(Threads REQUIRED)
target_link_libraries(streaming-core PUBLIC Threads::Threads Crow::Crow)
if(WIN32)
    target_link_libraries(streaming-core PUBLIC ws2_32 wsock32 mswsock)
endif()

add_executable(streaming-api
    src/main.cpp
)
target_link_libraries(streaming-api PRIVATE common Crow::Crow)

# El ejecutable usa la biblioteca del módulo (y hereda su estándar e includes).
target_link_libraries(streaming-api PRIVATE streaming-core)

# Advertencias estrictas para todos los objetivos del módulo.
foreach(target streaming-core streaming-api)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive-)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endforeach()

# ---------------------------------------------------------------------------
# Pruebas unitarias (activadas por defecto con TECFLIX_BUILD_TESTS)
# ---------------------------------------------------------------------------
option(TECFLIX_BUILD_TESTS "Construir las pruebas unitarias del modulo de streaming" ON)

if(TECFLIX_BUILD_TESTS)
    # GoogleTest: usar una instalacion del sistema si existe; si no, descargar una
    # version fija con FetchContent para garantizar reproducibilidad.
    find_package(GTest QUIET)
    if(NOT GTest_FOUND OR NOT TARGET GTest::gtest)
        include(FetchContent)
        # En MSVC, GoogleTest debe compartir el runtime (/MD) para evitar conflictos
        # de runtime al enlazar con nuestros objetivos.
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        # No instalar GoogleTest ni construir gmock (no se usa en estas pruebas).
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        set(BUILD_GMOCK OFF CACHE BOOL "" FORCE)
        FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG        v1.14.0
        )
        FetchContent_MakeAvailable(googletest)
    endif()

    # Habilita el registro de pruebas (ctest) para este directorio.
    enable_testing()

    # TestChildMain.cpp define su propio main (sin gtest_main) para poder reinvocar
    # el ejecutable como proceso auxiliar en modo --child.
    add_executable(streaming-api-tests
        tests/SystemProcessRunnerTest.cpp
        tests/TestChildMain.cpp
        tests/FFmpegTranscoderTest.cpp
        tests/UploadConfigTest.cpp
        tests/UploadValidatorTest.cpp
        tests/VideoStorageTest.cpp
        tests/AsioQuotaClientTest.cpp
        tests/UploadServiceTest.cpp
        tests/UploadControllerIntegrationTest.cpp
        tests/DashResourceStoreTest.cpp
        tests/DashControllerIntegrationTest.cpp
    )

    # Hereda C++20 y los encabezados de streaming-core; se enlaza con GTest::gtest
    # (no gtest_main) porque el main reside en TestChildMain.cpp.
    target_link_libraries(streaming-api-tests PRIVATE
        streaming-core
        GTest::gtest
    )

    # Misma rigurosidad de advertencias que el resto del modulo.
    if(MSVC)
        target_compile_options(streaming-api-tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(streaming-api-tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    # Registro de la prueba para ctest.
    add_test(NAME SystemProcessRunnerTests COMMAND streaming-api-tests)
endif()
