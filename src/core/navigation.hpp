#pragma once
#include "simulation.hpp"

namespace moonflight {
// Orbital state is km, km/s, seconds. Node components and delivered impulses are m/s.
State navigation_state_at(State state,double absolute_time);
Json navigation_target_state(const Simulation& simulation,const std::string& key,const std::string& observer_id="");
Json maneuver_axes(State state);
Json& maneuver_plan(Ship& ship);
Json normalize_maneuver_plan(const Json& raw,State current);
Json maneuver_export_plan(const Simulation& simulation,const Ship& ship);
void navigation_restore_plan(Simulation& simulation);
Json maneuver_add_node(Simulation&,double time,const std::string& parent_id="");
bool maneuver_node_editable(const Simulation&,const std::string& id);
Json maneuver_edit_node(Simulation&,const std::string& id,const Json& values);
void maneuver_commit_future_vectors(Simulation&,const Json& burn);
void maneuver_delete_node(Simulation&,const std::string& id);
void maneuver_roll_window(Simulation&);
Json maneuver_preview(Simulation&,bool force=false);
// For the HUD only. Full execution checks still use maneuver_preview().
struct ManeuverForecast {
    Json data=Json::object(),burn=Json::object();
};
ManeuverForecast maneuver_hud_forecast(Simulation&,bool force=false);
// Generic catalog target, patched-conic estimate and staged finite-thrust
// execution. Starting a transfer never writes position, velocity or fuel.
Json interplanetary_transfer_plan(Simulation&,const std::string& target);
Json interplanetary_transfer_assist(Simulation&,const std::string& target);
// Lunar TimeS fields are countdowns; event.time and state.t are absolute.
Json lunar_navigation_preview(Simulation&,double horizon_s=604800,int point_budget=640);
// Snapshot on the owning/UI thread; forecast can run on a worker and accesses
// no live Simulation, Catalog, UI, or mutable global state.
Json lunar_navigation_request(const Simulation&);
Json lunar_navigation_forecast(const Json& request,double horizon_s=604800,int point_budget=640);
Json plan_lunar_periapsis(Simulation&);
Json plan_lunar_capture(Simulation&,double minimum_altitude_km=100,bool circularize=true);
void maneuver_execute(Simulation&);
void maneuver_manual_align(Simulation&,const std::string& id,bool reverse=false);
// Player-authored node times are ignition epochs. Solver-generated
// rendezvous and capture windows still use their own centered timestamps.
double maneuver_ignition(const Json& plan,const Json& node,double seconds);
// Time left to coast before a required turn or ignition. Zero while turning.
double maneuver_coast_seconds(const Simulation&,const Ship&,const Json& plan,const Json& node);
void apply_maneuver_sites(Json& preview,const Json& prediction);
Json maneuver_burn_preview(const Simulation&,const Ship&,const Json& preview);
void maneuver_stop(Simulation&,const std::string& reason="手动停止 · 保留节点");
Json manual_maneuver_control(Simulation&,Ship&,double dt);
void record_manual_maneuver_impulse(Simulation&,Ship&,Vec2d acceleration_km_s2,double dt);
Json safe_rendezvous_acceleration(State,Vec2d requested_km_s2,double max_acceleration_km_s2);
Json start_rendezvous(Simulation&,const std::string& ship_id,const std::string& target_key,const Json& options=Json::object());
void cancel_rendezvous(Simulation&,const std::string& ship_id,const std::string& reason="手动取消");
Json rendezvous_guidance(Simulation&,Ship&,double dt);
// Shared dispatch: canonical manual nodes, final approach, then legacy finite-transfer nodes.
Json flight_navigation_control(Simulation&,Ship&,double dt);
void navigation_manual_takeover(Simulation&,const std::string& reason="手动接管");
}
