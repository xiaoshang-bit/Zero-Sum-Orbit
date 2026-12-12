#pragma once
#include <cstddef>
namespace moonflight {
// Authored parts include their independent armor frames. Panel leaves are
// expanded only by the runtime and retain a separate finite safety bound.
inline constexpr std::size_t MAX_BLUEPRINT_PARTS = 10000;
inline constexpr double MAX_BLUEPRINT_COORDINATE_M = 5000.;
inline constexpr std::size_t MAX_PANEL_LEAVES = 32;
inline constexpr std::size_t MAX_RUNTIME_PARTS = MAX_BLUEPRINT_PARTS * MAX_PANEL_LEAVES;
inline constexpr std::size_t MAX_BLUEPRINT_TEXT_BYTES = 64 * 1024 * 1024;
inline constexpr std::size_t MAX_FLIGHT_SAVE_BYTES = 256 * 1024 * 1024;
}
