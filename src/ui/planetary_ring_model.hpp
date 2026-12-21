#pragma once
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace moonflight::planetary_rings {
// Radii/widths: NASA PDS Ring-Moon Systems Node, Saturn/Uranus vital tables.
// Colors and sub-ringlet modulation are a visible-light rendering approximation.
struct Band {double inner,outer,optical_depth;std::array<double,3> color;double eccentricity=0,width_variation=0;};
struct Gap {double inner,outer;};
inline bool supported(const std::string& id){return id=="saturn"||id=="uranus";}
inline const std::vector<Band>& bands(const std::string& id){
    static const std::vector<Band> saturn{
        // Approximate lit-side albedos guided by Cassini PIA05421.
        // The main ring opacity comes from PPS, separately from this tint.
        {66900,74491,.0004,{.40,.37,.32}}, {74491,91975,.16,{.68,.655,.615}},
        {91975,99000,1.25,{.845,.789,.699}}, {99000,104000,2.4,{.86,.803,.717}},
        {104000,110000,3.6,{.875,.825,.748}}, {110000,116500,2.6,{.86,.81,.738}},
        {116500,117500,1.6,{.85,.795,.71}}, {117500,122050,.035,{.69,.66,.61}},
        {122050,136770,.65,{.812,.784,.73}}, {139826,140612,.055,{.73,.70,.63}},
        {140213,140235,.6,{.83,.80,.73}}, {166000,173200,.000001,{.62,.63,.65}},
        {180000,480000,.000005,{.46,.58,.70}}
    };
    static const std::vector<Band> uranus{
        {37850,41350,.0045,{.15,.145,.14}},
        {41838-.765,41838+.765,.3,{.18,.175,.17},.00102},
        {42234-1.14,42234+1.14,.5,{.18,.175,.17},.0019},
        {42571-1.165,42571+1.165,.3,{.18,.175,.17},.00106},
        {44718-4.23,44718+4.23,.4,{.19,.185,.18},.00076},
        {45661-4.745,45661+4.745,.3,{.19,.185,.18},.000442},
        {47176-.8,47176+.8,.4,{.18,.175,.17}},
        {47627-1.075,47627+1.075,.3,{.19,.185,.18},.001092},
        {48300-2.3,48300+2.3,.5,{.20,.195,.19}},
        {50024-1.15,50024+1.15,.1,{.18,.175,.17}},
        {51149-29.05,51149+29.05,1.2,{.24,.23,.215},.00794,.65},
        {65400,69200,.0000056,{.26,.17,.14}}, {89200,106200,.0000085,{.14,.20,.28}}
    };
    static const std::vector<Band> empty;
    return id=="saturn"?saturn:id=="uranus"?uranus:empty;
}
inline const std::vector<Gap>& gaps(const std::string& id){
    static const std::vector<Gap> saturn{{77748,77926},{87343,87610},{88686,88723},{90200,90221},{117500,117930},
        {118188,118284},{118590,118628},{118930,118967},{119402,119406},
        {119845,120086},{120231,120244},{120304,120316},{133423,133745},{136487,136522}};
    static const std::vector<Gap> empty;return id=="saturn"?saturn:empty;
}
// PDS mean radii take precedence over a single occultation of an
// eccentric ringlet. Resolve narrow material *inside* the larger gaps.
struct Ringlet {int inner,outer;double optical_depth;};
inline constexpr std::array<Ringlet,8> saturn_ringlets{{
    {77867,77890,4.0}, {87480,87539,1.8}, {88702,88719,1.0}, {90138,90200,.45},
    {117806,117824,1.5}, {117907,117909,.18}, {118234,118263,.1}, {120037,120078,1.0}
}};
inline double outer_radius(const std::string& id){return id=="saturn"?480100.:id=="uranus"?106300.:0.;}
// Game-world projection: every body and ring is viewed directly from above.
// Physical pole data below is reference metadata, never a rendering tilt.
inline constexpr std::array<double,3> render_pole(){return {0.,0.,1.};}
// J2000 IAU pole (RA/Dec from NASA fact sheets), converted to the map's
// ecliptic top-down screen axes (+x world x, +y minus world y, viewer +z).
inline std::array<double,3> pole_screen(const std::string& id,double seconds=0){
    constexpr double radians=3.14159265358979323846/180.;
    const double centuries=seconds/(36525.*86400.);
    const double ra=(id=="saturn"?40.589-.036*centuries:257.311)*radians;
    const double dec=(id=="saturn"?83.537-.004*centuries:-15.175)*radians;
    const double obliquity=23.439281*radians;
    const double x=std::cos(dec)*std::cos(ra),y=std::cos(dec)*std::sin(ra),z=std::sin(dec);
    return {x,-(std::cos(obliquity)*y+std::sin(obliquity)*z),-std::sin(obliquity)*y+std::cos(obliquity)*z};
}
}
