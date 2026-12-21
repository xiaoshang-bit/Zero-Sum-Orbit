#pragma once
#include "simulation.hpp"
#include "tracking.hpp"
#include <atomic>
#include <memory>

namespace moonflight {
// Stop/join sensor workers before a dynamically loaded host unloads this module.
void shutdown_system_workers();
// All coordinates crossing this boundary are explicit double precision km or m.
// Neither the simulator nor these systems use Godot vector/Variant types.
bool line_of_sight(Vec2d a, Vec2d b, double time);
// Synchronous batch of queries with unchanged part structure/definitions and
// crew manifest. Mutable flags/power remain fresh. End before firing, resource
// consumption, damage, refit or any other classification-changing command.
void with_capability_queries(Simulation&,const std::function<void()>& queries);
Json communication_state(Simulation& simulation, const std::string& ship_id);
Json sensor_state(Simulation& simulation, const std::string& ship_id);
// Shared flight sensor switch; applies immediately without advancing time.
void set_sensor_power(Simulation&,const std::string& observer_id,bool enabled);
bool radar_can_lock(Simulation&,const std::string& observer_id,const std::string& key);
void radar_lock_target(Simulation&,const std::string& observer_id,const std::string& key);
bool mark_enemy(Simulation& simulation, const std::string& target_key, bool enemy = true);
void set_enemy_ai(Simulation& simulation, const std::string& target_key, bool active);
// Explicit per-vessel friendly pilot. Enabling never changes faction; taking
// over a vessel is a separate explicit command. Merely switching the current
// vessel never changes this setting on either vessel.
bool friendly_ai_proxy_enabled(const Ship&);
void set_friendly_ai_proxy(Simulation&,const std::string& ship_id,bool enabled);
// Assign an already accepted maneuver or rendezvous to its own ship's pilot.
void set_friendly_ai_proxy_for_plan(Simulation&,const std::string& ship_id);
void set_ai_difficulty(Simulation&,const std::string& faction,const std::string& level);
std::string ai_difficulty(const Simulation&,const Ship&);
// A cockpit estimate based only on the observer's solved track; never a launch interlock.
Json kkv_launch_advisory(const Simulation&,const std::string& ship_id,const std::string& part_id,const std::string& target_key);
Json weapon_readiness(Simulation& simulation, const std::string& ship_id,
                      const std::string& part_id, const std::string& target_key);
Json impact_damage(Catalog& catalog, Json& part, double energy_joule,
                   double area_m2, std::string kind = "impact");
Json impact_damage_at(Catalog& catalog, Json& part, double energy_joule,
                      double area_m2, const Json& contact);
// Read-only residual prediction; preserves the committing path's layer order,
// local damage, restricted BLE, and intrinsic tank protection arithmetic.
double impact_damage_residual_at(Catalog&,const Json& part,double energy_joule,
                                 double area_m2,const Json& contact);
void validate_tank_material_protection(const Catalog&,Json& part);
Json whipple_critical_diameter(const Json& parameters);
void fire_weapon(Simulation& simulation, std::string kind);
void fire_ship_weapon(Simulation& simulation, const std::string& ship_id,
                      const std::string& kind, const std::string& target_id,
                      const std::string& part_id = "");
void detonate_projectile(Simulation& simulation, const std::string& projectile_id);
// Payload events use type fragment-burst/nuclear-burst and carry exact time,
// barycentric position (km), velocity (km/s), headingRad, ownerFaction, reason
// and actual fragments count. Newly born fragments advance the remaining step.
void update_systems(Simulation& simulation, double dt);
Json plan_transfer(Simulation& simulation, std::string target_id, double transfer_seconds);
void execute_plan(Simulation& simulation);
Json navigation_control(Simulation& simulation, Ship& ship, double dt);
void record_navigation_impulse(Simulation& simulation, const std::string& ship_id,
                               Vec2d acceleration_km_s2, double dt);
Json laboratory_trial(Catalog& catalog, Json parameters, const std::atomic<bool>* cancel=nullptr);
// Persistent, independent vacuum bench. Each call advances a bounded slice;
// source completion does not stop rigid bodies, leaks or the observation clock.
class LaboratorySession {
    struct Impl;std::shared_ptr<Catalog> catalog_owner_;std::unique_ptr<Impl> impl_;
public:
    LaboratorySession(Catalog&,Json parameters);
    LaboratorySession(std::shared_ptr<Catalog>,Json parameters);
    ~LaboratorySession();
    LaboratorySession(const LaboratorySession&)=delete;
    LaboratorySession& operator=(const LaboratorySession&)=delete;
    void advance(double simulation_seconds,double wall_budget_seconds=.004,const std::atomic<bool>* cancel=nullptr);
    Json report(bool include_timeline=true) const;
    // Hand off the preceding display buffer only after the lab job has joined.
    Json live_report();
    void recycle_live_report(Json& previous);
    bool source_active() const;
    double time() const;
    double presentation_rate() const;
};
}
