#pragma once
#include <godot_cpp/variant/vector2.hpp>
#include <cmath>
#include <algorithm>
namespace godot {
// A centre may be well outside the viewport while its enlarged hull is visible.
inline bool flight_hull_visible(Vector2 center,Vector2 viewport,double radius_m,double pixels_per_m){
    if(!std::isfinite(center.x)||!std::isfinite(center.y)||!std::isfinite(radius_m)||!std::isfinite(pixels_per_m))return false;
    const double extent=std::max(1.,radius_m)*pixels_per_m+8.;
    return center.x+extent>=0&&center.y+extent>=0&&center.x-extent<=viewport.x&&center.y-extent<=viewport.y;
}
}
