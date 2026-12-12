#include "laser_optics.hpp"
namespace moonflight {
namespace {
double positive(double value,double fallback){return std::isfinite(value)&&value>0?value:fallback;}
}
LaserEnergyBudget laser_energy_budget(const Json& specification,double electrical_j){
    const double source=std::isfinite(electrical_j)?std::max(0.,electrical_j):0;
    const double efficiency=std::clamp(number(specification,"opticalEfficiency",.4),0.,1.);
    const double optical=source*efficiency;
    return {source,optical,source-optical};
}
LaserFootprint laser_footprint(const Json& specification,double distance_m){
    const double distance=std::isfinite(distance_m)?std::max(0.,distance_m):0;
    const double wavelength=positive(number(specification,"wavelengthM"),1.07e-6);
    const double aperture=positive(number(specification,"apertureM"),.18);
    const double quality=std::max(1.,positive(number(specification,"beamQualityM2"),1.3));
    const double floor=positive(number(specification,"minimumSpotRadiusM"),.003);
    const double jitter=std::max(0.,number(specification,"pointingJitterRad",1.5e-6));
    // A Gaussian fills 80% of the clear diameter. Focusing at the target gives
    // w = M² lambda R/(pi w_aperture). Independent per-axis RMS pointing noise
    // broadens the Gaussian by 2 sigma, since sigma_intensity = w/2.
    const double diffraction=quality*wavelength*distance/(PI*.4*aperture);
    const double pointing=2*jitter*distance;
    const double radius=std::sqrt(floor*floor+diffraction*diffraction+pointing*pointing);
    return {radius,PI*radius*radius/2,diffraction,pointing};
}
double laser_circular_capture(const LaserFootprint& footprint,double target_radius_m){
    const double radius=std::max(0.,target_radius_m),w=std::max(1e-12,footprint.radius_m);
    return std::clamp(-std::expm1(-2*radius*radius/(w*w)),0.,1.);
}
double laser_rectangular_capture(const LaserFootprint& footprint,double lo,double hi,double depth_m){
    if(!(hi>lo)||!(depth_m>0))return 0;
    const double scale=std::sqrt(2.)/std::max(1e-12,footprint.radius_m);
    return std::clamp(.5*(std::erf(hi*scale)-std::erf(lo*scale))*std::erf(depth_m*.5*scale),0.,1.);
}
double laser_surface_capacity(double area,double exposure,double density,double specific_heat,double diffusivity,double thickness){
    // Transient diffusion depth. These are documented engineering estimates,
    // not a substitute for a multilayer ablation/material phase solver.
    const double skin=std::min(positive(thickness,.01),std::max(1e-5,2*std::sqrt(positive(diffusivity,1e-5)*std::max(0.,exposure))));
    return std::max(1e-6,std::max(0.,area)*positive(density,2700)*positive(specific_heat,700)*skin);
}
}
