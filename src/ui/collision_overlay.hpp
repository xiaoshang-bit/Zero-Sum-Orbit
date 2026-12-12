#pragma once
#include "godot/app.hpp"

namespace godot {
struct CollisionOverlayProjection {
    std::vector<std::array<Vector2,2>> segments;
    size_t parts=0,rings=0,rcs_parts=0,rcs_rings=0,rcs_segments=0;
};
CollisionOverlayProjection project_collision_overlay(const moonflight::Catalog&,const moonflight::Json&,moonflight::Vec2d origin,Vector2 viewport,double scale,double angle);
void draw_collision_overlay(MoonFlightApp&,MoonFlightCanvas*,const moonflight::Json&,moonflight::Vec2d origin,double scale,double angle);
}
