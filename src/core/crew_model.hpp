#pragma once
#include "common.hpp"

namespace moonflight {
// Exterior dimensions describe the actual capsule envelope. Habitation is an
// absolute, shared space budget rather than a density calibrated to a part ID.
// The defaults are conservative game design estimates for a working cabin,
// not a mission-independent aerospace certification criterion.
struct CrewHabitation {
    double gross_volume_m3=0,pressurized_volume_m3=0,usable_volume_m3=0,equipment_volume_m3=0;
    double volume_per_person_m3=0,internal_length_m=0,internal_diameter_m=0;
    bool adult_access=false;
    int capacity=0;
};
double crew_volume_m3(double width,double height);
double crew_surface_area_m2(double width,double height);
CrewHabitation crew_habitation(const Json& base,double width,double height);
int crew_capacity(const Json& base,double width,double height);
double crew_dry_mass_kg(const Json& base,double width,double height);
bool crew_has_frame(const Json& part);
double crew_frame_offset(double width,double height);
double crew_frame_mass(double width,double height,double density);
}
