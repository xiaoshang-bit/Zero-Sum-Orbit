#pragma once
#include "core/common.hpp"
namespace godot {
class MoonFlightApp;
bool apply_panel_fixture(MoonFlightApp& app,const std::string& kind);
moonflight::Json panel_ui_self_test(MoonFlightApp* app);
}
