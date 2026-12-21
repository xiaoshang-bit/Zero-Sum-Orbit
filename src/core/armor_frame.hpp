#pragma once
#include "catalog.hpp"

namespace moonflight {
// Authored stations are local metres, strictly increasing in x. Exactly two
// stations have base=true; all other stations are removable end extrusions.
bool is_armor_frame(const Json& part);
bool armor_frame_host_eligible(const Catalog&,const Json& part);
Json default_armor_frame_nodes(double length_m=2.5,double diameter_m=1.04);
void normalize_armor_frame(Json& part);
std::vector<Vec2d> armor_frame_profile(const Json& part);
// Only player-authored stations and material layers define the shell profile.
std::vector<Vec2d> armor_frame_side_profile(const Json& frame,int side,bool armor=true);
// Discard retired automatic-magazine bookkeeping without moving any part.
void clear_automatic_armor_mounts(Json& part);
// The complete beam/gap/layer offset tapers to zero at a closed non-base tip.
// The reference is retained when a damaged frame is cut into physical sections.
double armor_frame_offset_factor(const Json& frame,double local_x);
// Returns the actual aligned cylindrical host ID, or empty when free-standing.
std::string armor_frame_anchor(const Catalog&,const Json& frame,const Json& parts,double tolerance_m=.03);
void fit_armor_frame(const Catalog&,Json& frame,const Json& host);
void edit_armor_frame(const Catalog&,Json& frame,const Json& parts,const std::string& command,const Json& args);
// Local, hollow beam/shell polygons. Never a filled construction envelope.
std::vector<std::vector<Vec2d>> armor_frame_geometry(const Json& frame,bool armor=true);
std::vector<std::vector<Vec2d>> armor_frame_layer_geometry(const Json& frame,int layer_index);
std::vector<std::vector<Vec2d>> armor_frame_layer_projection(const Json& frame,int layer_index);
void configure_armor_frame_definition(const Catalog&,const Json& frame,Json& definition);
// Keep physical spans separate from the visible contact points. The old
// impact-effects queue can expire while a plate remains in service.
inline constexpr size_t armor_opening_limit=512;
const Json& armor_frame_openings(const Json& frame);
void preserve_legacy_frame_openings(Json& frame);
struct FrameContactArt {double radius_m=0.;bool melt=false;};
// Severity is an INCREMENT of local stack erosion, normalized to the complete
// stack's physical work/ablation energy (1 = through every layer and the rail).
// Subthreshold increments accumulate; they never immediately remove a layer.
// Thermal wounds cover both sides. No destroyed flag or generic fragmentation.
void armor_frame_damage(Json& frame,Vec2d local_hit,double radius_m,double severity,bool thermal=false,bool erode_rail=true,double rail_load_factor=1,FrameContactArt art={});
int armor_frame_layers_lost(const Json& frame,Vec2d material_local_hit);
// Import old integral cages/jackets without moving or replacing their vessels.
void migrate_legacy_armor_frames(const Catalog&,Json& parts,bool allow_layout=true);
// Import-only attachment seats. These never merge another cylindrical hull.
void append_legacy_frame_connections(const Catalog&,const Json& parts,Json& edges);
Json without_legacy_frame_connections(const Catalog&,const Json& parts,const Json& edges);
// Live physical seats on independent rails/cladding. References are frame-to-
// accessory, so stale cached edges never become permanent hull-to-hull welds.
void append_armor_surface_connections(const Catalog&,const Json& parts,Json& edges);
void attach_armor_surface_components(const Catalog&,const Json& parts,std::vector<Json>& components);
// Called AFTER finding ordinary hull components. Frames never join those
// components; a frame spanning a hull break is clipped into torn sections.
void distribute_armor_frames(const Catalog&,const Json& parts,std::vector<Json>& components);
// Runtime split only. Place fixed wrecks after live connectivity and frame cuts
// are final, before computing the mass or re-centring any resulting hull.
void distribute_armor_wrecks(const Json& original,std::vector<Json>& groups,size_t fallback_index=0);
}
