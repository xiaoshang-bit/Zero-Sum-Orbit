#include "ui/maneuver_drag.hpp"
#include <iostream>
#include <stdexcept>

using namespace moonflight;

int main(){
    // Construct test positions with eccentric anomaly, independently of the
    // UI's true-anomaly conversion. Include retrograde and rotated ellipses.
    constexpr double a=17000.,mu=398600.435507;
    const double unit=std::sqrt(a*a*a/mu),period=2*PI*unit,epoch=123456.;
    int cases=0;
    for(double e:{0.,.06,.54,.85})for(double sense:{-1.,1.}){
        const double peri=1.38;
        auto point=[&](double E){
            return rotate({a*(std::cos(E)-e),sense*a*std::sqrt(1.-e*e)*std::sin(E)},peri);
        };
        auto mean=[&](double E){return E-e*std::sin(E);};
        orbit_display_detail::Elements el;
        el.ex=e*std::cos(peri);el.ey=e*std::sin(peri);el.e=e;
        el.rp=a*(1.-e);el.ra=a*(1.+e);el.h=sense*std::sqrt(mu*a*(1.-e*e));el.focus.mu=mu;
        constexpr double start=2.95;
        el.position=point(start);
        for(int i=1;i<360;++i){
            const double E=start+i*PI/180.;
            const double dt=(mean(E)-mean(start))*unit;
            for(int lap:{0,2}){
                const double initial=(lap+.1)*period;
                const auto t=maneuver_drag::ellipse_time(el,point(E),epoch,epoch+initial,initial,epoch+2e9,true);
                if(std::abs(t-epoch-lap*period-dt)>1e-6)throw std::runtime_error("wrong future pass");
                ++cases;
            }
        }
        // A coast constrained by other maneuvers stays on its own branch.
        for(double dir:{-1.,1.}){
            const double E=start+dir*.2;
            const double dt=(mean(E)-mean(start))*unit;
            for(bool first:{true,false}){
                const auto t=maneuver_drag::ellipse_time(el,point(E),epoch,epoch+10.,10.,epoch+.7*period,first);
                if(std::abs(t-epoch-dt)>1e-6)throw std::runtime_error("jumped revolution on a partial coast");
                ++cases;
            }
        }
    }
    std::cout<<"maneuver_drag passed "<<cases<<"\n";
}
