#pragma once
#include "core/simulation.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp; class Control; class OptionButton;
moonflight::Json* controlled_kkv(MoonFlightApp*);
moonflight::State controlled_vehicle_state(MoonFlightApp*);
bool select_flight_vehicle(MoonFlightApp&,const std::string& key);
void populate_flight_vehicles(MoonFlightApp&,OptionButton*);
void update_kkv_controls(MoonFlightApp&,double dt=0);
bool kkv_control_action(MoonFlightApp&,const String&);
bool kkv_control_numeric(MoonFlightApp&,double,const String&);
bool kkv_control_key(MoonFlightApp&,int64_t,bool,bool);
void build_kkv_status(MoonFlightApp&,Control*);
void update_kkv_hud(MoonFlightApp&);
moonflight::Json kkv_control_ui_self_test(MoonFlightApp&);
}
