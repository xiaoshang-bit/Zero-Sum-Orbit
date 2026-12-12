#include "plume_control_preview.hpp"
#include "godot/app.hpp"
#include "core/cheats.hpp"
#include "core/kkv.hpp"
#include "core/systems.hpp"
namespace godot {using namespace moonflight;
std::optional<Json> paused_main_exhaust_preview(const MoonFlightApp& app,const Ship& ship){
 if(!app.sim||!app.sim->paused||ship.id!=app.sim->player_id||!app.sim->controlled_kkv_id.empty()||friendly_ai_proxy_enabled(ship))return std::nullopt;
 const auto& sim=*app.sim;Json jets=Json::array();if(!sim.engine_latched||!std::isfinite(sim.throttle)||sim.throttle<=0||ship.crashed||!sim.controllable(ship))return jets;
 const auto drive=sim.drive(ship,std::clamp(sim.throttle,0.,1.));
 const double demand=number(ship.runtime,"basePowerW")+number(ship.runtime,"externalPowerW")+number(drive,"powerW"),generation=number(ship.runtime,"generationW");
 // Identical readiness rule to the HUD: finite stored charge can supply an
 // instantaneous ignition; an empty battery requires generation to cover it.
 if(!flight_cheat(sim.settings,ship,"infiniteElectricity")&&number(ship.stats,"energyWh")<=1e-8&&generation+1e-8<demand)return jets;
 return drive.at("jets");
}
std::optional<double> paused_kkv_exhaust_preview(const MoonFlightApp& app,const Json& projectile){
 if(!app.sim||!app.sim->paused||app.sim->controlled_kkv_id!=text(projectile,"id")||kkv_ai_enabled(projectile))return std::nullopt;
 // The core's completed ejection state is authoritative. A slider cannot
 // preview ignition through the launcher door or with an exhausted motor.
 if(!controllable_kkv(*app.sim,projectile)||!flag(projectile,"linkConnected")||!flag(projectile,"manualEngineLatched")||number(projectile,"remainingDvMS")<=0||text(projectile,"status")=="ejecting"||number(projectile,"age")<number(projectile,"motorEnableAgeS"))return 0.;
 const double setting=number(projectile,"manualThrottleSetting",1.);return std::isfinite(setting)?std::clamp(setting,0.,1.):0.;
}
}
