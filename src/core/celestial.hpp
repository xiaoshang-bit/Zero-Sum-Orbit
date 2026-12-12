#pragma once
#include "common.hpp"
namespace moonflight {
// Mean sidereal periods in NASA's Earth and Moon fact sheets, in seconds.
constexpr double EARTH_SIDEREAL_ROTATION_S=23.9345*3600.;
constexpr double MOON_SIDEREAL_ROTATION_S=655.720*3600.;
double celestial_spin_period(const std::string& body_id);
double celestial_spin_angle(const std::string& body_id,double simulation_seconds);
// Orthographic disk -> longitude/latitude. Rotation changes longitude, never
// the screen orientation of the globe's pole. Texture U intentionally repeats.
Vec2d celestial_surface_uv(double disk_x,double disk_y,double spin);
}
