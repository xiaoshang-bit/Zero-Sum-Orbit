#pragma once
#include "godot/app.hpp"

namespace godot {
struct PartViewSector {double minimum=0,maximum=0;std::string kind;moonflight::Vec2d origin;};
std::vector<PartViewSector> part_view_sectors(const moonflight::Catalog&,const moonflight::Json&);
bool part_view_selected(const MoonFlightApp&,const MoonFlightCanvas*,const moonflight::Json&);
bool part_view_cutaway(const MoonFlightApp&,const MoonFlightCanvas*,const moonflight::Json&);
bool part_view_crew_marker(const MoonFlightApp&,const MoonFlightCanvas*,const moonflight::Json&);
bool part_view_indicator_visible(const MoonFlightApp&,const MoonFlightCanvas*,const moonflight::Json&,moonflight::Vec2d local_point);
bool part_view_contains(const moonflight::Catalog&,const moonflight::Json&,moonflight::Vec2d);
void draw_blueprint_sectors(MoonFlightApp&,MoonFlightCanvas*,const moonflight::Json&,Vector2,double,double);
bool apply_part_view_fixture(MoonFlightApp&,const std::string&);
moonflight::Json part_view_self_test(MoonFlightApp*);
}
