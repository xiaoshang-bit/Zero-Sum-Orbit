#pragma once
#include "common.hpp"

namespace moonflight {
class BlueprintEditor;
class Catalog;

inline constexpr std::size_t MAX_PART_DECALS = 64;
struct DecalHit { int part = -1; int decal = -1; };

// The cursor and a new stamp's orientation are in blueprint space (m, radians).
// Stored artwork and surface outlines use unmirrored part-local coordinates.
Vec2d decal_local(const Json& part, Vec2d at);
Vec2d decal_world(const Json& part, Vec2d local);
// Projected y and signed surface distance on the visible half-cylinder.
// A zero radius leaves planar artwork unchanged.
double decal_radius(const Catalog&, const Json& part);
double decal_arc(double y, double radius);
double decal_project(double arc, double radius);
bool decal_host(const Catalog&, const Json& part);
std::vector<std::vector<Vec2d>> decal_surfaces(const Catalog&, const Json& part, bool cutaway);
int pick_decal_host(const Catalog&, const Json& parts, Vec2d at, bool cutaway);
DecalHit pick_decal(const Catalog&, const Json& parts, Vec2d at, bool cutaway);
Json make_decal(const Json& part, const std::string& id, Vec2d at, double width, double height,
                double angle = 0, double opacity = 1, bool mirrored = false);
void normalize_decals(Json& part);

// Standalone commands record one undo step. Callers can also group drag updates
// with the editor's existing begin_edit/end_edit transaction.
int add_decal(BlueprintEditor&, int part, const Json& decal);
bool set_decal(BlueprintEditor&, int part, int index, const Json& decal);
bool erase_decal(BlueprintEditor&, int part, int index);
}
