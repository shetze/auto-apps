#pragma once

#include "sensors-protocol.hpp"

namespace sensors {

struct SimulationConfig {
    int width = 100;
    int height = 30;
    unsigned fps = kDefaultFps;
};

// Pure deterministic simulation: no real camera, capture device or USB access.
// The same signed obstacle clearance drives the scene and ultrasonic echoes.
Ultrasonic simulate_ultrasonic(std::int32_t distance_mm, std::uint32_t epoch,
                               std::uint32_t sequence);
CameraFrame simulate_camera(const SimulationConfig &config, std::int32_t distance_mm,
                            std::uint32_t epoch, std::uint32_t sequence);

} // namespace sensors
