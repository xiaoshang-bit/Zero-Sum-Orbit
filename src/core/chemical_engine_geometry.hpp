#pragma once
#include "ntr_geometry.hpp"
namespace moonflight {
struct ChemicalEngineOutlet {Vec2d center;double radius=0,thrust_fraction=1;};
struct ChemicalEngineBand {size_t surface=0;double axial=0,width=0,lift=0;NtrMaterial material=NtrMaterial::PolishedSteel;double fastener_radius=0;};
struct ChemicalEngineRib {size_t surface=0;double fraction=0,width=0;NtrMaterial material=NtrMaterial::PolishedSteel;};
// All coordinates are local metres, installation +X, exhaust -X. Reference
// image right maps to local -Y. Small optical fittings/pipes are not SAT bodies.
struct ChemicalEngineGeometry : NtrGeometry {
    std::vector<ChemicalEngineOutlet> outlets;
    std::vector<ChemicalEngineBand> bands;
    std::vector<ChemicalEngineRib> ribs;
    std::vector<size_t> rear_pipes;
};
bool is_chemical_engine_definition(const Json&);
ChemicalEngineGeometry chemical_engine_geometry(const Json&);
// Fast descriptor lookup; does not construct surfaces or collision geometry.
std::vector<ChemicalEngineOutlet> chemical_engine_outlets(const Json&);
std::vector<Vec2d> chemical_engine_mount_interface(const Json&);
double chemical_surface_radius(const NtrSurface&,double axial_m);
double chemical_surface_slope(const NtrSurface&,double axial_m);
std::vector<Vec2d> chemical_surface_render_profile(const NtrSurface&,int subdivisions=40);
}
