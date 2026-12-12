#pragma once
#include "catalog.hpp"
#include <array>
namespace moonflight {
constexpr int PANEL_THERMAL_NODES=4;
bool is_panel_leaf(const Json& part);
// Canonical local-Y mounting end; mirroring is applied by the caller's geometry.
double panel_root_sign(const Json& part);
// Design and runtime use the same mounting end. Without an authored end, only
// nearby non-panel hardware can select it; an unrelated distant hull cannot.
double panel_mount_root_sign(const Catalog&,const Json& part,const Json& parts);
Vec2d panel_root_position(const Catalog&,const Json& part,const Json& parts);
// Resizing/extending an existing design changes its tip, keeping its root fixed.
void preserve_panel_root(const Catalog&,Json& next,const Json& previous,const Json& parts);
// Metres relative to the root centre; this coordinate does not normalize by
// current width/height. Runtime leaves preserve the aggregate's texture phase.
Vec2d panel_material_position(const Json& part,const Json& definition,Vec2d local,double root_sign);
void validate_panel_root_sign(const Json& part);
void validate_panel_leaf(const Json& part);
void apply_panel_leaf_definition(const Json& part,Json& definition);
bool panel_connection_allowed(const Json& a,const Json& b);
bool panel_hinge_connected(const Json& a,const Json& b);
Json expand_panel_parts(const Catalog&,const Json& parts);
Json collapse_panel_parts(const Catalog&,const Json& parts);
Json normalize_panel_runtime_blueprint(const Catalog&,const Json& blueprint);
void initialize_panel_thermal(Json& part,const Json& definition);
void validate_panel_thermal(const Json& part);
void strip_panel_thermal(Json& part);
// Updates only leaf poses, maintaining a fixed mounting end while folded.
void update_panel_leaf_poses(Json& parts);
bool panel_has_root_circuit(const Json& part);
double panel_actuator_share(const Json& part);
bool set_panel_group_deployed(Json& parts,const std::string& id,bool deployed);
struct PanelHeatInput {
    Json* part=nullptr;const Json* definition=nullptr;
    // circuit_delta_k is actual signed loop joules / total leaf capacity.
    // All of that exchange enters/leaves cell zero, not the whole panel.
    double capacity_j_k=1,source_temperature_k=285,circuit_delta_k=0;
    double radiating_area_m2=0,emissivity=0;
};
// Four finite-volume cells per leaf; backward-Euler conduction is conservative
// and remains stable at time warp without unbounded thermal substeps.
void advance_panel_thermal(std::vector<PanelHeatInput>& inputs,double dt,bool never_overheat=false);
std::array<double,PANEL_THERMAL_NODES> panel_temperature_nodes(const Json& part);
double panel_local_temperature(const Json& part,double root_to_tip);
double panel_radiated_power_w(const Json& part,const Json& definition);
}
