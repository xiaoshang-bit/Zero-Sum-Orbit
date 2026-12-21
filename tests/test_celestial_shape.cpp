#include "core/celestial_shape.hpp"
#include "core/celestial_system.hpp"
#include "core/simulation.hpp"
#include <iostream>
#include <stdexcept>

using namespace moonflight;
namespace {
void check(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}
State local(const std::string& id, double x, double y, double t=0.) {
    const auto b = body(id,t);
    return {b.x+x,b.y+y,b.vx,b.vy,0.,0.,t};
}
void profile_test(const std::string& id, double min_km, double max_km) {
    const auto& radii=celestial_shape_samples(id);
    const auto& b=require_celestial_body(id);
    auto limits=std::minmax_element(radii.begin(),radii.end());
    check(std::abs(*limits.first*b.radius_km-min_km)<.02,id+" minimum projected extent");
    check(std::abs(*limits.second*b.radius_km-max_km)<.02,id+" maximum projected extent");
    check(celestial_shape_extent(id)==*limits.second,id+" broad phase extent");
    for (size_t i=0; i<radii.size(); ++i) {
        double a=(i+.5)*2*PI/radii.size();
        double ratio=.5*(radii[i]+radii[(i+1)%radii.size()]);
        check(std::abs(celestial_shape_radius(id,a-2*PI)-ratio)<1e-10,id+" wrapped samples");
        double t=b.spin_period_s*.725;
        auto point=rotate({b.radius_km*ratio,0.},a+celestial_spin_angle(id,t));
        const State on=local(id,point.x,point.y,t);
        check(std::abs(celestial_surface_gap(id,on))<.000003,id+" rotating contour");
        const State above=local(id,point.x*1.001,point.y*1.001,t);
        check(sweep_irregular_surface(above,above,id).id.empty(),id+" outside");
        const State below=local(id,point.x*.999,point.y*.999,t);
        check(sweep_irregular_surface(below,below,id).id==id,id+" inside");
    }
}
void crossing(const std::string& id, const std::string& ref, double speed) {
    const double r=body(id,0.).r;
    const auto a=local(id,2*r,0.);
    const auto b=local(id,-2*r,0.,4*r/speed);
    const auto hit=sweep_irregular_surface(a,b,ref);
    check(hit.id==id&&hit.fraction>0.&&hit.fraction<.5,id+" crossing entry");
    check(std::abs(hit.normal.length()-1)<1e-10&&hit.normal.x>.5,id+" outward normal");
    auto at=local(id,(2-4*hit.fraction)*r,0.,b.t*hit.fraction);
    check(std::abs(celestial_surface_gap(id,at))<.000004,id+" entry accuracy");
}
void simulation_case(Catalog& c,const std::string& id,double speed) {
    Simulation sim(&c);
    sim.reset(c.presets.at(0),false);
    sim.settings["indestructible"]=true;
    sim.settings["realtimeBudget"]=false;
    auto& s=*sim.player();
    const double r=body(id,0.).r*celestial_shape_radius(id,0.);
    s.state=local(id,r+.05,0.);
    s.state.vx-=speed;
    if(id=="phobos")check(primary_body(s.state)=="mars","Phobos contact outside its SOI");
    sim.advance(.07/speed);
    check(text(s.runtime,"lastSurfaceBody")==id,id+" integrated ship impact");
    check(celestial_surface_gap(id,s.state)>0.,id+" hull stays outside the surface");
    check(s.state.vx-body(id,s.state.t).vx>-.5*speed,id+" entry velocity resolved");
}
}

int main(int argc,char** argv) {
    Catalog c;
    c.load(argc>1?argv[1]:"godot/data");
    profile_test("phobos",11.31,13.90);
    profile_test("deimos",5.37,7.81);
    profile_test("haumea",852.,1161.);
    check(!irregular_celestial_shape("earth")&&celestial_shape_radius("earth",.678)==1.,"Earth remains spherical");
    check(celestial_soi_radius("phobos")<body("phobos",0.).r,"Phobos SOI regression fixture");
    crossing("phobos","mars",20.);
    crossing("deimos","mars",200.);
    crossing("haumea","sun",500.);
    auto initial=local("haumea",0.,1000.);
    auto final=local("haumea",0.,1000.,celestial_spin_period("haumea")/2);
    check(sweep_irregular_surface(initial,final,"haumea").id=="haumea","rotation alone can cause contact");
    auto clear=local("deimos",0.,5.95);
    check(celestial_surface_gap("deimos",clear)>0.&&sweep_irregular_surface(clear,clear,"deimos").id.empty(),"Deimos short-axis clearance");
    const double tip=celestial_shape_radius("phobos",0.)*body("phobos",0.).r;
    auto hull=local("phobos",tip+.003,0.);
    check(sweep_irregular_surface(hull,hull,"mars",.005).id=="phobos","hull clearance");
    check(sweep_irregular_surface(hull,hull,"mars",.001).id.empty(),"tiny hull clearance");
    simulation_case(c,"phobos",.1);
    simulation_case(c,"phobos",20.);
    simulation_case(c,"deimos",5.);
    simulation_case(c,"haumea",10.);
    std::cout<<"Celestial shape tests passed\n";
}
