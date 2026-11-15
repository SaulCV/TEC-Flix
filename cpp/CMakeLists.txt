cmake_minimum_required(VERSION 3.16)
project(Tecflix LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_subdirectory(common)
add_subdirectory(users-api)
add_subdirectory(metadata-api)
add_subdirectory(streaming-api)

