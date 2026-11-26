cmake_minimum_required(VERSION 3.20)
project(users-api)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ENABLE_COVERAGE "Habilitar instrumentacion de cobertura gcov" OFF)

if(ENABLE_COVERAGE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(--coverage -O0 -g)
    add_link_options(--coverage)
endif()

include(FetchContent)

# 1. Configurar Asio
FetchContent_Declare(
        asio
        GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
        GIT_TAG asio-1-30-2
)
FetchContent_MakeAvailable(asio)

set(ASIO_INCLUDE_DIR "${asio_SOURCE_DIR}/asio/include" CACHE PATH "Ruta de Asio")
include_directories(${ASIO_INCLUDE_DIR})

# 2. Configurar Crow
set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        crow
        GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
        GIT_TAG v1.2.0
)
FetchContent_MakeAvailable(crow)

FetchContent_GetProperties(crow)
include_directories("${crow_SOURCE_DIR}/include")

# 3. Configurar GoogleTest
set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
FetchContent_Declare(
        googletest
        GIT_REPOSITORY https://github.com/google/googletest.git
        GIT_TAG v1.15.2
)
FetchContent_MakeAvailable(googletest)

find_package(Threads REQUIRED)

# 4. Librería central reutilizable
add_library(users_core STATIC
        include/models/User.hpp
        include/models/UserDTOs.hpp
        include/utils/SHA256.hpp
        include/utils/UserValidator.hpp
        src/utils/UserValidator.cpp
        src/btree/BTreeNode.hpp
        src/btree/BTree.hpp
        include/storage/IUserRepository.hpp
        include/storage/BTreeUserRepository.hpp
        src/storage/BTreeUserRepository.cpp
        include/service/UserService.hpp
        src/service/UserService.cpp
        include/api/UserController.hpp
        src/api/UserController.cpp
)

target_include_directories(users_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(users_core PUBLIC
        common
        Threads::Threads
        Crow::Crow
)

if(WIN32)
    target_link_libraries(users_core PUBLIC
            ws2_32
            wsock32
            mswsock
    )
endif()

# 5. Ejecutable principal
add_executable(users-api
        src/api/main.cpp
)
target_link_libraries(users-api PRIVATE users_core)

# 6. Suite de Pruebas Unitarias
enable_testing()
add_executable(users_tests
        tests/test_users_core.cpp
)
target_link_libraries(users_tests PRIVATE
        users_core
        GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(users_tests)