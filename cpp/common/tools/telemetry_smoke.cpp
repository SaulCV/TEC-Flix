// Programa de prueba: simula un servicio activo durante un minuto
// para validar que las métricas llegan al dashboard.
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>

#include "telemetry.h"

namespace {
constexpr std::chrono::seconds kDuration{60};
constexpr std::chrono::milliseconds kPause{500};
constexpr int kWorkIterations = 2'000'000;
}  // namespace

int main() {
    Telemetry telemetry("telemetry-smoke");
    std::cout << "Enviando metricas durante " << kDuration.count() << " segundos..." << std::endl;

    const auto end = std::chrono::steady_clock::now() + kDuration;
    double accumulated = 0.0;
    while (std::chrono::steady_clock::now() < end) {
        for (int i = 0; i < kWorkIterations; ++i) {
            accumulated += std::sqrt(static_cast<double>(i));
        }
        std::this_thread::sleep_for(kPause);
    }

    std::cout << "Listo (" << accumulated << ")" << std::endl;
    return 0;
}