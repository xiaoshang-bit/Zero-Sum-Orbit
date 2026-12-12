#pragma once
#include <algorithm>
#include <cmath>

namespace moonflight {
inline constexpr double VIEW_SCALE_MIN=1e-4;
inline constexpr double VIEW_SCALE_MAX=100000.;
inline constexpr double FLIGHT_SCALE_BASE=35.;
inline constexpr double VIEW_PAN_MAX=1e9;
inline double clamp_view_scale(double scale){
    return std::isfinite(scale)?std::clamp(scale,VIEW_SCALE_MIN,VIEW_SCALE_MAX):FLIGHT_SCALE_BASE;
}
// The flight canvas submits local meshes with an exact final camera transform.
// Two construction levels per octave bound one-pixel stroke drift to .19 px.
inline double flight_mesh_construction_scale(double view_scale){
    return std::exp2(std::round(std::log2(clamp_view_scale(view_scale))*2.)*.5);
}
}
