cmake_minimum_required(VERSION 3.20)
project(metadata-api)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

option(ENABLE_COVERAGE "Habilitar instrumentacion de cobertura gcov" OFF)

if(ENABLE_COVERAGE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
    add_compile_definitions(ENABLE_COVERAGE)
endif()

include(FetchContent)

# 1. Asio
FetchContent_Declare(
        asio
        URL https://github.com/chriskohlhoff/asio/archive/refs/tags/asio-1-30-2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(asio)

set(ASIO_INCLUDE_DIR "${asio_SOURCE_DIR}/asio/include" CACHE PATH "Ruta de Asio")
include_directories(${ASIO_INCLUDE_DIR})

# 2. Crow
set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        Crow
        URL https://github.com/CrowCpp/Crow/archive/refs/tags/v1.2.0.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(Crow)

# 3. MongoDB C++ Driver
if(WIN32)
    set(CMAKE_PREFIX_PATH "C:/msys64/ucrt64" CACHE PATH "" FORCE)
endif()

set(BUILD_VERSION "4.6.2" CACHE STRING "" FORCE)
set(ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_UNINSTALL OFF CACHE BOOL "" FORCE)
set(BSONCXX_POLY_USE_STD ON CACHE BOOL "" FORCE)

FetchContent_Declare(
        mongocxx
        URL https://github.com/mongodb/mongo-cxx-driver/releases/download/r4.6.2/mongo-cxx-driver-r4.6.2.tar.gz
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(mongocxx)

# 4. GoogleTest
if(NOT TARGET GTest::gtest_main)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.15.2
            GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(googletest)
endif()

find_package(Threads REQUIRED)

# Librería central reutilizable
add_library(metadata_core STATIC
        src/models/VideoMetadata.hpp
        src/utils/VideoValidator.hpp
        src/utils/VideoValidator.cpp
        src/repository/IVideoRepository.hpp
        src/repository/MongoVideoRepository.hpp
        src/repository/MongoVideoRepository.cpp
        src/service/MetadataService.hpp
        src/service/MetadataService.cpp
        src/controller/MetadataController.hpp
        src/controller/MetadataController.cpp
)

target_include_directories(metadata_core PUBLIC src)

target_link_libraries(metadata_core PUBLIC
        common
        Threads::Threads
        Crow::Crow
        mongocxx_shared
        bsoncxx_shared
)

if(WIN32)
    target_link_libraries(metadata_core PUBLIC
            ws2_32
            wsock32
            mswsock
    )
endif()

# Ejecutable principal
add_executable(metadata-api src/main.cpp)
target_link_libraries(metadata-api PRIVATE metadata_core)

# Suite de Pruebas Unitarias
enable_testing()
add_executable(metadata_tests
        tests/test_metadata_core.cpp
)
target_link_libraries(metadata_tests PRIVATE
        metadata_core
        GTest::gtest
)

if(ENABLE_COVERAGE AND WIN32)
    target_link_options(metadata_tests PRIVATE -Wl,--export-all-symbols)
endif()

include(GoogleTest)
gtest_discover_tests(metadata_tests DISCOVERY_TIMEOUT 30)
# El ejecutable va en su propia carpeta (build/metadata-api/), igual que las otras APIs.
# En la raíz de build/ chocaría con la carpeta del mismo nombre.
set_target_properties(metadata-api PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
