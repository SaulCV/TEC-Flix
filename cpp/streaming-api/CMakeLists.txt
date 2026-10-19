add_executable(streaming-api
    src/main.cpp
)

target_compile_features(streaming-api PRIVATE cxx_std_20)

target_include_directories(streaming-api PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
    target_compile_options(streaming-api PRIVATE /W4 /permissive-)
else()
    target_compile_options(streaming-api PRIVATE -Wall -Wextra -Wpedantic)
endif()
