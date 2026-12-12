#pragma once
#include "catalog.hpp"
namespace moonflight {
// Vacuum, grey-body emission in a rectangular spectral band. Spectral radiance
// uses W/(m² sr µm); band-integrated radiance uses W/(m² sr), not exitance.
struct InfraredBand {double minimum_um=8,maximum_um=14;};
double infrared_spectral_radiance(double temperature_k,double wavelength_um);
double infrared_band_radiance(double temperature_k,double emissivity=1,InfraredBand band={});
double infrared_brightness_temperature(double band_radiance,InfraredBand band={});
struct InfraredImagingOptions {
    InfraredBand band{};
    int width=320,height=240;
    double distance_km=1,time_s=0,aperture_m=.25,netd_k=.12,signal_quality=1;
};
InfraredImagingOptions infrared_imaging_options(const Json& detector,double distance_km,int width,int height,double time_s=0);
struct InfraredFrame {int width=0,height=0;std::vector<float> radiance;std::vector<uint8_t> rgba;Json diagnostics;};
// local_m is unmirrored part-local space. This optical mask never changes mass,
// cooling area, structural contacts, or the medium-precision collision proxy.
double infrared_panel_coverage(const Json& part,const Json& definition,Vec2d local_m,double footprint_m=0);
InfraredFrame infrared_ship_frame(const Catalog&,const Json& parts,const Json& mass_properties,double heading,const InfraredImagingOptions&);
InfraredFrame infrared_projectile_frame(const Json& projectile,double heading,const InfraredImagingOptions&);
}
