#pragma once
#include "orbit.hpp"
namespace moonflight {
struct KineticContactResponse {
 Vec2d projectile_ms,body_ms,impulse_ns;
 double body_omega=0,available_normal_j=0,deposited_j=0;
};
// A massive, point-like projectile contacts a translating/rotating finite body.
// retention=+sqrt(transmission) passes through; -restitution rebounds. The
// opposite impulse and angular impulse preserve momentum, while |retention|<=1
// makes the change in mechanical energy nonpositive in every inertial frame.
inline KineticContactResponse kinetic_contact_response(Vec2d projectile_ms,Vec2d body_ms,double omega,double mass,double body_mass,double inertia,Vec2d lever_m,Vec2d normal,double retention){
 KineticContactResponse out{projectile_ms,body_ms,{},omega};
 mass=std::max(1e-9,mass);body_mass=std::max(1e-9,body_mass);inertia=std::max(1e-9,inertia);normal=normal/std::max(1e-12,normal.length());retention=std::clamp(retention,-1.,1.);
 auto relative=projectile_ms-body_ms-Vec2d{-omega*lever_m.y,omega*lever_m.x};double vn=relative.dot(normal),arm=lever_m.x*normal.y-lever_m.y*normal.x;
 if(vn>=0)return out;double inverse=1/mass+1/body_mass+arm*arm/inertia,j=-vn*(1-retention)/inverse;out.impulse_ns=normal*j;
 out.projectile_ms=projectile_ms+out.impulse_ns/mass;out.body_ms=body_ms-out.impulse_ns/body_mass;out.body_omega=omega-arm*j/inertia;
 out.available_normal_j=.5*vn*vn/inverse;out.deposited_j=std::max(0.,-j*vn-.5*inverse*j*j);return out;
}
// Explicit game survival envelope for the existing macroscopic gun rounds.
// It is not a reflection model for an ion/electron beam or a hypervelocity
// normal impact. A high tangential speed alone does not force a rigid rebound.
inline bool kinetic_ricochet_allowed(double relative_speed_ms,double normal_speed_ms,bool penetrated,int previous_bounces){
 return !penetrated&&previous_bounces<4&&relative_speed_ms>1&&normal_speed_ms>0&&normal_speed_ms<2000&&normal_speed_ms/relative_speed_ms<std::cos(65*PI/180);
}
}
