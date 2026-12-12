#pragma once
#include "catalog.hpp"
namespace moonflight {
// Reuse immutable stationary envelopes across a pointer gesture. The broad
// phase only selects nearby hosts; the existing surface/SAT rules still snap.
class AssemblyPlacementIndex {
public:
    Json nearby(const Catalog&,const Json& candidate,const Json& moving,const Json& all_parts,const std::string& root_id,double distance=.22) const;
private:
    struct Bounds {double left=0,right=0,bottom=0,top=0;};
    mutable const Catalog* catalog_=nullptr;
    mutable uint64_t epoch_=0;
    mutable Json parts_;
    mutable std::vector<Bounds> bounds_;
};
// The exact single-part centre used by Catalog::mass_properties, including
// asymmetric armor, payload and panel offsets, in blueprint world coordinates.
Vec2d assembly_part_center(const Catalog&,const Json& part);
// candidate is the pointer/grid position of the anchor; moving contains the
// press-time assembly. The returned pose rotates the complete assembly rigidly.
Json magnetic_assembly_placement(const Catalog&,const Json& candidate,const Json& moving,const Json& all_parts,const std::string& root_id,double distance=.22);
// The world X centre line is independent of the surface toggle. Near it, seek
// legal surface/root-axis contact on that line before accepting a centre-only
// pose. If the line is obstructed, a legal surface pose wins over penetration.
// Surface/root-axis contact precedes grid fallback; the grid uses real centres.
Json assembly_placement(const Catalog&,const Json& candidate,const Json& moving,const Json& all_parts,const std::string& root_id,double step,bool surface,bool grid);
std::string armor_frame_drop_host(const Catalog&,const Json& parts,Vec2d point);
Json placed_assembly_parts(const Json& moving,const Json& anchor,const Json& placement);
bool assembly_part_contains(const Catalog&,const Json& part,Vec2d point);
}
