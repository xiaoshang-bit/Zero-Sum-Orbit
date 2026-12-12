#pragma once
#include "godot/app.hpp"

namespace godot {
bool designer_nodes_input(MoonFlightApp*,MoonFlightCanvas*,const Ref<InputEvent>&);
bool designer_nodes_command(MoonFlightApp*,const std::string&);
bool designer_nodes_selected(MoonFlightApp*,const std::string&);
std::set<std::string> designer_nodes_selection(MoonFlightApp*);
void designer_nodes_overlay(MoonFlightApp*,MoonFlightCanvas*);
void designer_nodes_cancel(MoonFlightApp*);
}
