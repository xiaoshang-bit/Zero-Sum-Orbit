#pragma once
#include "simulation.hpp"
namespace moonflight {
using CollisionRing=std::vector<Vec2d>;
using CollisionGeometry=std::vector<CollisionRing>;
struct SurfaceContact {Vec2d normal,point;double depth=0;};
CollisionGeometry part_collision_geometry(const Catalog&,const Json&,bool armor=true);
// Authored surface and its outer envelope are separate from the cheaper
// physical proxy, so appearance, existing welds and broad-phase bounds agree.
CollisionGeometry part_surface_geometry(const Catalog&,const Json&,bool armor=true);
CollisionGeometry part_extent_hull(const Catalog&,const Json&,bool armor=true);
bool convex_surface_contact(const CollisionRing&,const CollisionRing&,SurfaceContact&,double margin=0);
void resolve_rigid_body_contacts(Simulation&,const std::map<std::string,State>&,double dt,bool spatial_index=true);
void resolve_fragment_contacts(Simulation&,const std::map<std::string,State>&,double dt,bool spatial_index=true);
struct FragmentCollisionStats {size_t fragments=0,grid_queries=0,possible_part_pairs=0,candidate_part_pairs=0,narrow_phase_pairs=0;};
// Diagnostics for the most recent call; not world state and never serialized.
FragmentCollisionStats last_fragment_collision_stats();
struct ContactPassStats {size_t local_hull_builds=0,local_hull_reuses=0,bounds_tests=0,bounds_rejections=0,world_transforms=0,temporal_bounds_tests=0,temporal_bounds_rejections=0,body_queries=0,body_candidates=0,body_index_nodes=0,body_refits=0,body_fallbacks=0;double local_geometry_ms=0,local_copy_ms=0,local_cleanup_ms=0,body_query_ms=0,narrow_ms=0,state_write_ms=0;};
ContactPassStats last_rigid_contact_pass_stats();
ContactPassStats last_fragment_contact_pass_stats();
// Cumulative pure local-fragment geometry memo diagnostics on this thread.
// No world positions, velocities, contact outcomes or simulation state cached.
Json fragment_geometry_cache_profile();
CollisionRing collision_convex_hull(CollisionRing);
CollisionRing clip_convex_halfplane(const CollisionRing&,Vec2d normal,double maximum);
double polygon_area(const CollisionRing&);
Vec2d polygon_centroid(const CollisionRing&);
}
