cmake_minimum_required(VERSION 3.20)
project(users-api)

set(CMAKE_CXX_STANDARD 20)

include(FetchContent)

# 1. Configurar Asio
FetchContent_Declare(
        asio
        GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
        GIT_TAG asio-1-30-2
)
FetchContent_MakeAvailable(asio)

# Es obligatorio definir esta variable para que Crow pueda compilar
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

# 3. Crear ejecutable
add_executable(users-api
        src/api/main.cpp
        src/btree/BTreeNode.hpp
        src/btree/BTree.hpp
        include/models/User.hpp
)

# 4. Incluir tu carpeta local
target_include_directories(users-api PRIVATE include)

find_package(Threads REQUIRED)

# 5. Enlazar librerías
target_link_libraries(users-api
        common
        Threads::Threads
        Crow::Crow
)

if(WIN32)
    target_link_libraries(users-api
            ws2_32
            wsock32
            mswsock
    )
endif()