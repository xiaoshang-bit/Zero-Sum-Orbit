#pragma once
#include "orbit_display.hpp"

namespace moonflight::maneuver_drag {

// The same local ellipse as the current-orbit renderer. A transfer, an
// impact or a different map frame has no repeatable on-screen revolution.
inline bool closed(const orbit_display_detail::Elements& el,const std::string& frame){
    return el.finite&&el.reference==frame&&std::abs(el.h)>1e-9&&el.e<1.-1e-8&&
           el.rp>el.focus.r&&el.ra<orbit_display_detail::local_domain(el,true,el.ra);
}

// Relative vectors are in the orbital plane (positive Y up). Convert true
// anomaly to mean anomaly so dragging near either apsis follows the cursor.
inline double mean_anomaly(const orbit_display_detail::Elements& el,Vec2d radius){
    const double peri=std::atan2(el.ey,el.ex);
    const double nu=(std::atan2(radius.y,radius.x)-peri)*(el.h<0?-1.:1.);
    const double E=std::atan2(std::sqrt(1.-el.e*el.e)*std::sin(nu),el.e+std::cos(nu));
    return E-el.e*std::sin(E);
}

inline double ellipse_time(const orbit_display_detail::Elements& el,Vec2d pointer,
                           double epoch,double current,double initial_delay,double latest,bool first){
    const double a=(el.rp+el.ra)*.5;
    const double period=2*PI*std::sqrt(a*a*a/el.focus.mu);
    const double phase=mean_anomaly(el,pointer)-mean_anomaly(el,el.position);
    const double elapsed=phase*(period/(2*PI));
    // A first node normally belongs to the next pass of the selected point.
    // Keep any whole revolutions explicitly scheduled before the drag began.
    if(first){
        const double lap=std::floor(std::max(0.,initial_delay)/period);
        const double start=epoch+lap*period;
        if(start+period<=latest){
            const double offset=std::fmod(elapsed,period);
            return start+(offset<0?offset+period:offset);
        }
    }
    // A preceding burn or a following node can bound this coast. Remain on
    // the continuous branch nearest the current node, then apply the limits.
    return current+std::remainder(elapsed-(current-epoch),period);
}
}
