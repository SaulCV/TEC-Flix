#pragma once

#include <cstdint>

// Lee el consumo de recursos del proceso actual (Linux).
class ProcessStats {
public:
    // Memoria residente (RAM) que usa el proceso, en bytes.
    static int64_t residentMemoryBytes();

    // Tiempo total de CPU (usuario + sistema) que ha usado el proceso, en segundos.
    static double cpuTimeSeconds();
};