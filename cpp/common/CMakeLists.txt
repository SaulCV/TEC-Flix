find_package(opentelemetry-cpp CONFIG REQUIRED)

add_library(common
    src/telemetry.cpp
    src/process_stats.cpp
)
target_include_directories(common PUBLIC include)
target_link_libraries(common PUBLIC ${OPENTELEMETRY_CPP_LIBRARIES})
if(WIN32)
    target_link_libraries(common PRIVATE psapi)
endif()

# Herramienta para validar el envío de métricas al dashboard
add_executable(telemetry-smoke tools/telemetry_smoke.cpp)
target_link_libraries(telemetry-smoke PRIVATE common)