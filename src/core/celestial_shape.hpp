#pragma once
#include "orbit.hpp"
#include "celestial.hpp"
#include <array>

namespace moonflight {
// Body-fixed polar radii in units of the catalog mean radius. Sample i is
// at angle i * 2*pi/N from +X. Interpolate across the seam and add
// celestial_spin_angle(id, t) to the local angle to obtain the world angle.
inline constexpr std::size_t CELESTIAL_SHAPE_SAMPLES = 256;
using CelestialRadii = std::array<double, CELESTIAL_SHAPE_SAMPLES>;
bool irregular_celestial_shape(const std::string& id);
const CelestialRadii& celestial_shape_samples(const std::string& id);
double celestial_shape_extent(const std::string& id);
double celestial_shape_radius(const std::string& id, double local_angle);

// Signed radial clearance in km. Negative inside the solid surface.
double celestial_surface_gap(const std::string& id, const State& s);
struct CelestialContact {
    std::string id;
    double fraction = 1.;
    Vec2d normal;
    double depth_km = 0.;
};
// Relative segment vs rotating profile, including nearby moons outside
// their own SOI. An empty id means no contact. margin_km is a hull radius.
CelestialContact sweep_irregular_surface(const State& start, const State& end,
                                         const std::string& reference, double margin_km = 0.);
}
