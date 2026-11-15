find_package(opentelemetry-cpp CONFIG REQUIRED)

add_library(common src/telemetry.cpp)
target_include_directories(common PUBLIC include)
target_link_libraries(common PUBLIC ${OPENTELEMETRY_CPP_LIBRARIES})