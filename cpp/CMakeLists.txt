cmake_minimum_required(VERSION 3.16)
project(Tecflix LANGUAGES CXX)
option(ENABLE_COVERAGE "Habilitar instrumentacion de cobertura gcov" OFF)
option(TECFLIX_BUILD_TESTS "Compilar ejecutables de pruebas unitarias" OFF)

if(ENABLE_COVERAGE AND NOT MSVC)
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(TECFLIX_BUILD_TESTS)
    enable_testing()
endif()

add_subdirectory(common)
add_subdirectory(users-api)
add_subdirectory(metadata-api)
add_subdirectory(streaming-api)