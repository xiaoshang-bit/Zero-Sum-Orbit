#pragma once
#include <algorithm>
#include <cmath>
namespace moonflight {
// Implicit radiative cooling: C*T + dt*epsilon*sigma*A*T^4 = energy.
// The derivative is positive. Newton stays inside a maintained bracket; the
// fallback retains the original 35-step bisection for extreme inputs.
inline double passive_thermal_step(double t0,double capacity,double source,double area,double emissivity,double dt){
    double k=emissivity*5.670374419e-8*area,energy=capacity*std::max(3.,t0)+dt*source+dt*k*81,lo=3,hi=std::max(lo,std::min(20000.,energy/capacity)),t=hi;
    auto residual=[&](double x){double square=x*x;return capacity*x+dt*k*square*square-energy;};
    if(residual(hi)<=0)return hi;
    for(int i=0;i<12;++i){double f=residual(t);if(std::abs(f)<=capacity*2e-9)return t;if(f>0)hi=t;else lo=t;double candidate=t-f/(capacity+4*dt*k*t*t*t);if(candidate<=lo||candidate>=hi)candidate=(lo+hi)/2;t=candidate;}
    for(int i=0;i<35;++i){t=(lo+hi)/2;if(residual(t)>0)hi=t;else lo=t;}return (lo+hi)/2;
}
}
