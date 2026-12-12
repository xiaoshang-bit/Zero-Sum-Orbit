#include "orbit_display_selftest.hpp"
#include "orbit_display.hpp"
#include "navigation_display_selftest.hpp"
#include <chrono>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
State ellipse(){
    const auto earth=body("earth",0);const double e=.04,nu=.45,p=(R_EARTH+400)*(1+e),r=p/(1+e*std::cos(nu)),k=std::sqrt(MU_EARTH/p);
    const auto position=rotate({r*std::cos(nu),r*std::sin(nu)},.35),velocity=rotate({-k*std::sin(nu),k*(e+std::cos(nu))},.35);
    return {earth.x+position.x,earth.y+position.y,earth.vx+velocity.x,earth.vy+velocity.y,0,0,0};
}
double difference(const OrbitDisplayCurve& before,const OrbitDisplayCurve& after,double pixels_per_km){
    if(before.points.size()!=after.points.size())throw std::runtime_error("Orbit display sequence unexpectedly changed its fixed angular grid");
    double largest=0;for(size_t i=0;i<before.points.size();++i)largest=std::max(largest,(after.points[i]-before.points[i]).length()*pixels_per_km);return largest;
}
}
Json orbit_display_self_test(){
    int checks=0;auto check=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(std::string("Orbit display: ")+why);};
    constexpr int frames=120;constexpr double dt=1./60.,scale=.1;const auto begun=std::chrono::steady_clock::now();
    State physical=ellipse();const auto original=physical;OrbitDisplayCurve before,cached;check(orbit_display_conic(physical,physical.t,scale,before),"local bound ellipse uses the actual current-conic draw path");cached=before;
    int changed=0,plateaus=0,legacy_changed=0,legacy_plateaus=0;double maximum_step=0,legacy_maximum_step=0,total_step=0;Json trace=Json::array();
    const auto initial_apsides=orbit_display_apsides(physical,physical.t,scale);
    for(int frame=0;frame<frames;++frame){
        physical=rk4_thrust(physical,dt,[&](double epoch){const auto at=body("earth",epoch);Vec2d radial{physical.x-at.x,physical.y-at.y};radial=radial/radial.length();return Vec2d{-radial.y,radial.x}*.001;});
        const auto untouched=state_to_json(physical);OrbitDisplayCurve current;check(orbit_display_conic(physical,physical.t,scale,current),"every burn frame is drawn from its current osculating state");
        check(current.closed&&(current.points.front()-current.points.back()).length()==0,"each current conic closes exactly without a seam");
        const double step=difference(before,current,scale);maximum_step=std::max(maximum_step,step);total_step+=step;if(step>1e-8)++changed;else ++plateaus;
        const auto old=cached;if(frame%30==29)cached=current;const double old_step=difference(old,cached,scale);legacy_maximum_step=std::max(legacy_maximum_step,old_step);if(old_step>1e-8)++legacy_changed;else ++legacy_plateaus;
        trace.push_back({{"frame",frame+1},{"timeS",physical.t},{"stepPixels",step},{"halfSecondHoldStepPixels",old_step},{"pointCount",current.points.size()}});
        check(state_to_json(physical)==untouched,"display evaluation never changes physical position, velocity, fuel or epoch");before=std::move(current);
    }
    check(changed==frames&&plateaus==0,"continuous burn has a changed rendered conic on all120 consecutive physical frames");
    check(legacy_changed==4&&legacy_plateaus==116,"the explicit500ms timing counterfactual contains116 held frames");
    check(maximum_step<.2&&legacy_maximum_step>maximum_step*20,"per-frame geometry removes the old large boundary jump without averaging physical states");
    const auto final_apsides=orbit_display_apsides(physical,physical.t,scale);check(initial_apsides.resolved&&final_apsides.resolved&&(final_apsides.apoapsis-initial_apsides.apoapsis).length()>.1,"genuine burn-driven apsis movement remains visible rather than frozen");
    OrbitDisplayCurve paused;check(orbit_display_conic(physical,physical.t,scale,paused),"paused conic remains available");for(int i=0;i<60;++i){OrbitDisplayCurve same;check(orbit_display_conic(physical,physical.t,scale,same)&&difference(paused,same,scale)==0,"paused display does not extrapolate a moving trajectory");}
    int hidden_circular=0,hidden_near_circular=0,visible_eccentric=0;double max_elliptic_ap_error=0,max_coast_curve_error=0,legacy_radial_ap_step=0;Vec2d prior_radial;OrbitDisplayCurve coast_curve;check(orbit_display_conic(original,original.t,scale,coast_curve),"coast comparison uses the same current draw helper");
    const double period=number(orbital_elements(original),"period");
    for(int frame=0;frame<frames;++frame){
        const auto circle=conic_state_at(circular_state("earth",400,.35),frame*period/frames);const auto centre=body("earth",circle.t);auto circle_apsides=orbit_display_apsides(circle,circle.t,scale);if(!circle_apsides.resolved)++hidden_circular;
        Vec2d radial{circle.x-centre.x,circle.y-centre.y};radial=radial/radial.length()*-(R_EARTH+400);if(frame)legacy_radial_ap_step=std::max(legacy_radial_ap_step,(radial-prior_radial).length());prior_radial=radial;
        auto near=circle;near.vx=centre.vx+(near.vx-centre.vx)*(1+1e-7*std::sin(frame*.37));near.vy=centre.vy+(near.vy-centre.vy)*(1+1e-7*std::sin(frame*.37));if(!orbit_display_apsides(near,near.t,scale).resolved)++hidden_near_circular;
        const auto coast=conic_state_at(original,frame*period/frames);const auto focus=body("earth",coast.t),first_focus=body("earth",original.t);const auto apsides=orbit_display_apsides(coast,coast.t,scale);if(apsides.resolved&&apsides.has_apoapsis)++visible_eccentric;
        max_elliptic_ap_error=std::max(max_elliptic_ap_error,((apsides.apoapsis-Vec2d{focus.x,focus.y})-(initial_apsides.apoapsis-Vec2d{first_focus.x,first_focus.y})).length());
        OrbitDisplayCurve current;check(orbit_display_conic(coast,coast.t,scale,current),"coasting ellipse remains on the same cheap draw path");for(size_t i=0;i<current.points.size();++i)current.points[i]=current.points[i]-Vec2d{focus.x-first_focus.x,focus.y-first_focus.y};max_coast_curve_error=std::max(max_coast_curve_error,difference(coast_curve,current,scale));
    }
    check(hidden_circular==frames&&hidden_near_circular==frames,"exact and visually unresolved near-circular apsides never follow the vessel radial direction");
    check(visible_eccentric==frames&&max_elliptic_ap_error<1e-6,"resolved eccentric apsides remain physically defined throughout a full orbit");
    check(max_coast_curve_error<1e-6,"a coasting ellipse retains the same inertial polygon grid instead of resampling a ship-rotating grid");
    OrbitDisplayCurve lunar;const auto moon=circular_state("moon",100,.4);check(orbit_display_conic(moon,moon.t,.18,lunar)&&lunar.reference=="moon"&&lunar.closed,"local lunar coast uses the current-conic display");
    auto escape=original;const auto earth=body("earth",0);escape.vx=earth.vx+(escape.vx-earth.vx)*1.6;escape.vy=earth.vy+(escape.vy-earth.vy)*1.6;OrbitDisplayCurve fallback;check(orbit_display_conic(escape,escape.t,scale,fallback)&&!fallback.closed&&!fallback.impacted&&(fallback.points.front()-fallback.points.back()).length()>1000,"an escape leg is continuously displayed without being closed into an invented ellipse");check(!orbit_display_apsides(escape,escape.t,scale).has_apoapsis,"an open conic has no fabricated apoapsis");
    auto falling=original;falling.vx=earth.vx+(falling.vx-earth.vx)*.7;falling.vy=earth.vy+(falling.vy-earth.vy)*.7;check(orbit_display_conic(falling,falling.t,scale,fallback)&&!fallback.closed&&fallback.impacted,"surface-intersecting conics stop at their real impact rather than closing through a body");check(std::abs((fallback.impact-Vec2d{earth.x,earth.y}).length()-R_EARTH)<1e-7,"current conic impact endpoint is precisely on the physical surface");
    check(orbit_display_apsides(original,original.t,1e-5).resolved,"a reliable eccentric ellipse retains its true AP even in a far overview");
    const auto navigation_geometry=navigation_display::regression_checks();
    const double milliseconds=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begun).count();
    return {{"passed",true},{"assertions",checks},{"navigationDisplay",navigation_geometry},{"consecutiveFrames",frames},{"changedFrames",changed},{"plateauFrames",plateaus},{"maximumStepPixels",maximum_step},{"totalStepPixels",total_step},{"halfSecondCadenceCounterfactual",{{"changedFrames",legacy_changed},{"plateauFrames",legacy_plateaus},{"maximumStepPixels",legacy_maximum_step},{"sameCurrentCurveHeldForFrames",30}}},{"circularApsidesHiddenFrames",hidden_circular},{"nearCircularApsidesHiddenFrames",hidden_near_circular},{"eccentricApsidesVisibleFrames",visible_eccentric},{"eccentricApsisMaxErrorKm",max_elliptic_ap_error},{"coastCurveMaxErrorPixels",max_coast_curve_error},{"legacyCircularRadialFallbackMaxStepKm",legacy_radial_ap_step},{"elapsedCpuMs",milliseconds},{"trace",trace},{"scope","Actual current-conic/apsis draw helper executed over120 RK4-thrust physical frames and a complete unforced conic orbit;500ms holding is an explicitly labelled timing counterfactual. Pure native model proof, not a GPU-frame-rate or pixel-video claim."}};
}
}
