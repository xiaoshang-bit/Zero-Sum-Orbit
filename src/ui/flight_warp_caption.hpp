#pragma once
#include "flight_hud_shared.hpp"
#include "core/time_warp.hpp"
#include <algorithm>

namespace godot::flight_ui {
inline String warp_status_caption(MoonFlightApp* app){
    const auto& sim=*app->sim;
    String result=app->tr_text("设定 ")+num(sim.warp,sim.warp<1.?1:0)+s("×");
    if(!sim.paused&&sim.actual_warp+std::max(.02,sim.warp*.03)<sim.warp)
        result+=app->tr_text(" · 实际 ")+num(sim.actual_warp,1)+s("×");
    if(!sim.paused&&sim.physics_limited)result+=app->tr_text(" · 性能受限");
    return result;
}
}
