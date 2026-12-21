#pragma once

#include "godot/debug_hardware_metrics.hpp"
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/label.hpp>
#include <array>
#include <deque>
#include <utility>

namespace godot {
class MoonFlightApp;
class SubViewport;
class TextureRect;

struct DebugOverlayState {
    Control* root=nullptr;
    SubViewport* text_viewport=nullptr;
    TextureRect* text_layer=nullptr;
    Vector2 layout_size{-1,-1};
    Label* title=nullptr;
    Label* footer=nullptr;
    std::array<Label*,4> headings{};
    std::array<Label*,4> columns{};
    moonflight::diagnostics::HardwareMetricsSampler hardware;
    std::deque<std::pair<double,double>> frames; // monotonic seconds, real frame ms
    moonflight::Json snapshot=moonflight::Json::object();
    bool visible=false;
    double last_sample=-1e30,shown_at=0,last_cost_ms=0;
    float graph_top=0,line_height=16;
    int font_size=12;
};

void set_debug_overlay(MoonFlightApp&,bool visible);
bool debug_overlay_visible(const MoonFlightApp&);
void update_debug_overlay(MoonFlightApp&,double dt=0,bool force=false);
moonflight::Json debug_overlay_self_test(MoonFlightApp&);
}
