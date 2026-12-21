#pragma once
#include "core/navigation.hpp"
#include "navigation_display.hpp"
#include <optional>

namespace godot {
class MoonFlightApp;
struct NavigationPath {
    moonflight::navigation_display::Curve curve;
    moonflight::Json data=moonflight::Json::object();
    moonflight::Vec2d origin{},delta{};
    std::string reference;
    double span=0,width=0,height=0;
    uint64_t revision=0;
    bool hit=false;
};
struct NavigationScene {
    moonflight::ManeuverForecast forecast;
    NavigationPath path;
    // A previous sample from this gesture can refresh the dimmed line while
    // the next solve is running. It never supplies editor, hit or AI state.
    std::optional<moonflight::ManeuverForecast> intermediate;
    const moonflight::ManeuverForecast& map_forecast() const {
        return intermediate && drag_node.is_object()?*intermediate:forecast;
    }
    // The handle follows input while only a complete forecast replaces the curve.
    moonflight::Json drag_node;
    const moonflight::Json& display_node(const moonflight::Json& stored)const{
        return drag_node.is_object()&&moonflight::text(drag_node,"id")==moonflight::text(stored,"id")?drag_node:stored;
    }
    uint64_t revision=0;
};
NavigationScene& navigation_scene(MoonFlightApp*,bool force=false);
}
