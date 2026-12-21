#pragma once
#include "catalog.hpp"
#include "orbit.hpp"
#include "tank_venting.hpp"
#include <array>
namespace moonflight {
struct ThermalEmission {std::array<double,3> rgb{};double intensity=0;bool visible=false;};
ThermalEmission thermal_emission(double temperature,double emissivity=1);
// The same Planck spectrum/exposure, with a soft onset for dark-view panels.
ThermalEmission panel_thermal_emission(double temperature,double emissivity=1);
void record_surface_impact(Catalog&,Json& part,const Json& contact,double incident_j,double residual_j);
// Returns true if the load belongs to an individual member or compartment.
// positionLocalM, when available, is in the unreflected part frame.
bool local_part_damage(Catalog&,Json& part,const Json& contact,double fraction,bool through,bool* opened=nullptr);
// Capsule contacts are in the already mirrored part frame, in metres.
void apply_capsule_heat(Catalog&,Json& part,Vec2d at,Vec2d normal,double fraction,double radius,double now);
// Kinematics are metadata only; they do not change the damage calculation.
Json with_impact_kinematics(Json contact,State body,const Json& part,const Json& mass,
                            Vec2d outward_normal_world,Vec2d incoming_relative_ms);
struct ImpactEjectaParticle {Vec2d local_position_m,ejection_ms;double mass_kg=0,radius_m=0,temperature_k=285,lifetime_s=0;bool backface=false;};
struct ImpactEjecta {std::vector<ImpactEjectaParticle> particles;double energy_budget_j=0,energy_j=0,effective_mass_kg=0;};
ImpactEjecta impact_ejecta_particles(const Json& site,uint32_t seed,int limit=32);
State impact_ejecta_state(const Json& site,const ImpactEjectaParticle&,double absolute_time);
// Presentation-only snapshot of finite material released by complete rupture.
// The existing fluid solver remains the sole owner of tank mass and energy.
Json destruction_cloud(const Json& part,const Json& definition,State birth);
State destruction_cloud_state(const Json& cloud,double absolute_time);
void strip_fragment_emitters(Json& visual_source);
void rupture_tank_remnant(const Catalog&,Json& part,const Json& definition);
void validate_damage_visual_state(const Json& part);
}
