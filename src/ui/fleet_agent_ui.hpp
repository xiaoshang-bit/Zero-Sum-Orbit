#pragma once
#include "core/simulation.hpp"
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;class MoonFlightCanvas;class Control;class Button;
// Returns false for non-friendly contacts, whose normal marker stays intact.
bool friendly_map_marker(MoonFlightApp*,MoonFlightCanvas*,const moonflight::Json&,Vector2,Color&);
bool friendly_orbit_highlighted(const moonflight::Simulation&,const std::string& orbit_key,const std::string& picked_key);
Color friendly_orbit_ink(const moonflight::Simulation&,const std::string& orbit_key,const std::string& picked_key);
// Pure preparation shared by the renderer and selection regression tests.
// It must not issue CanvasItem drawing commands outside the draw callback.
struct MapOrbitContactStyle {bool designated=false,highlighted=false;Color ink;};
MapOrbitContactStyle map_orbit_contact_style(const moonflight::Simulation&,const moonflight::Json& contact,
    const std::string& active_target,const std::string& selected_kkv,const std::string& picked_key);
Button* build_fleet_agent_control(MoonFlightApp*,Control* parent);
void build_fleet_agent_frame(MoonFlightApp*,Control* parent);
void update_fleet_agent_frame(MoonFlightApp*);
bool apply_fleet_agent_fixture(MoonFlightApp&,const String&);
moonflight::Json fleet_agent_ui_self_test(MoonFlightApp*);
}
