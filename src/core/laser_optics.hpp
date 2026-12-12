#pragma once
#include "common.hpp"
namespace moonflight {
struct LaserEnergyBudget {double electrical_j=0,optical_j=0,waste_heat_j=0;};
LaserEnergyBudget laser_energy_budget(const Json& specification,double electrical_j);
// Target-focused Gaussian surrogate. radius_m is the 1/e² intensity radius;
// effective_area_m2 = P / peak irradiance. Vacuum propagation conserves power.
struct LaserFootprint {double radius_m=0,effective_area_m2=0,diffraction_radius_m=0,jitter_radius_m=0;};
LaserFootprint laser_footprint(const Json& specification,double distance_m);
double laser_circular_capture(const LaserFootprint&,double target_radius_m);
// Rectangular projected silhouette, measured from the central ray in metres.
// The 2D game estimates unresolved depth separately instead of inventing a
// distance-dependent disappearance of optical energy.
double laser_rectangular_capture(const LaserFootprint&,double transverse_min_m,double transverse_max_m,double depth_m);
double laser_surface_capacity(double area_m2,double exposure_s,double density_kg_m3=2700,double specific_heat_j_kg_k=700,double diffusivity_m2_s=1e-5,double thickness_m=.01);
}
