cmake_minimum_required(VERSION 3.20)
project(users-api)

set(CMAKE_CXX_STANDARD 20)

include(FetchContent)

FetchContent_Declare(
        asio
        GIT_REPOSITORY https://github.com/chriskohlhoff/asio.git
        GIT_TAG asio-1-30-2
)
FetchContent_MakeAvailable(asio)


set(ASIO_INCLUDE_DIR "${asio_SOURCE_DIR}/asio/include" CACHE PATH "Ruta de Asio")
include_directories(${ASIO_INCLUDE_DIR})

set(CROW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CROW_BUILD_TESTS OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
        Crow
        GIT_REPOSITORY https://github.com/CrowCpp/Crow.git
        GIT_TAG v1.2.0
)
FetchContent_MakeAvailable(Crow)



add_executable(users-api
        src/btree/BTreeNode.hpp
        src/btree/BTree.hpp
        src/btree/main.cpp
)

find_package(Threads REQUIRED)


target_link_libraries(users-api PRIVATE
        common
        Threads::Threads
        Crow::Crow
)
if(WIN32)
    target_link_libraries(users-api PRIVATE
            ws2_32
            wsock32
            mswsock
    )
endif()