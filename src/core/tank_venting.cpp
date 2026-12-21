#include "tank_venting.hpp"
#include "pressure_opening.hpp"
#include <stdexcept>
#include <array>
namespace moonflight {
namespace {
// These representative operating values and all closure coefficients are game
// assumptions, not fitted NASA/FAA test predictions. Data may override them.
struct Fluid {double rho=1000,cp=2200,latent=0,boil=293,triple=180,molar=.16,initial=293,pressure=250000,cd=.62,conductance=8;bool cryo=false,volatile_liquid=false,gaseous=false;};
Fluid properties(const Catalog& c,const Json& part){
    Fluid f;auto id=text(part,"fuelId");if(id=="liquid-oxygen")f={1142,1700,213000,90.19,54.36,.032,90.19,250000,.62,8,true};else if(id=="liquid-methane")f={423,3500,510000,111.66,90.69,.01604,111.66,250000,.62,8,true};else if(id=="liquid-hydrogen")f={70.5,9700,445000,20.27,13.8,.002016,20.27,250000,.62,8,true};else if(id=="liquid-rp1")f={807,2010,0,293,180,.17,293,250000,.62,8,false};
    auto it=c.liquids.find(id);if(it!=c.liquids.end()){const auto& d=*it;f.rho=number(d,"densityKgM3",f.rho);f.cp=number(d,"liquidSpecificHeatJkgK",f.cp);f.latent=number(d,"latentHeatJkg",f.latent);f.boil=number(d,"boilingTemperatureK",f.boil);f.triple=number(d,"minimumLiquidTemperatureK",f.triple);f.molar=number(d,"molarMassKgMol",f.molar);f.initial=number(d,"referenceTemperatureK",f.initial);f.pressure=number(d,"storagePressurePa",f.pressure);f.cd=number(d,"orificeDischargeCoefficient",f.cd);f.conductance=number(d,"wallConductanceWm2K",f.conductance);f.cryo=flag(d,"cryogenic",f.cryo);f.volatile_liquid=flag(d,"volatile",false);f.gaseous=flag(d,"gaseous",false);if(f.gaseous)f.cp=number(d,"gasSpecificHeatCvJkgK",1.5*8.314462618/f.molar);}f.rho=std::clamp(f.rho,1.,3000.);f.cp=std::clamp(f.cp,50.,30000.);f.cd=std::clamp(f.cd,.05,1.);return f;
}
// Volatile ambient propellants need phase equilibrium without acquiring the
// cryogenic visual/destruction classification. Existing fluids retain their model.
bool phase_change(const Fluid& f){return (f.cryo||f.volatile_liquid)&&f.latent>0;}
constexpr double gamma_gas=1.4,gas_constant=8.314462618;
double volume(const Json& d,const Fluid& f){return std::max(1e-6,number(d,"tankVolumeM3",number(d,"capacityKg",1)/f.rho/.98));}
double saturation(const Fluid& f,double t){if(!phase_change(f))return 0;double r=gas_constant/f.molar;return 101325*std::exp(std::clamp(f.latent/r*(1/f.boil-1/std::max(f.triple,t)),-70.,14.));}
double vapor_equilibrium(const Fluid& f,double mass,double tank_volume,double t){if(!phase_change(f)||mass<=0)return 0;double rhov=saturation(f,t)/((gas_constant/f.molar)*t);rhov=std::min(rhov,f.rho*.75);return std::clamp(rhov*std::max(0.,tank_volume-mass/f.rho)/std::max(.01,1-rhov/f.rho),0.,mass);}
double energy(const Fluid& f,double mass,double vapor,double t){return mass*f.cp*t+vapor*f.latent;}
void equilibrate(const Fluid& f,double mass,double tank_volume,double u,double& t,double& vapor){
    if(mass<=1e-12){t=f.triple;vapor=0;return;}if(!phase_change(f)){vapor=0;t=std::clamp(u/(mass*f.cp),3.,20000.);return;}
    double lo=f.triple,hi=std::max(f.initial*2,u/(mass*f.cp));double low_vapor=vapor_equilibrium(f,mass,tank_volume,lo);
    // At the liquid-range floor, retain an energy-limited undersaturated ullage;
    // freezing/solid sublimation are outside this liquid-only approximation.
    if(u<=energy(f,mass,low_vapor,lo)){t=lo;vapor=std::clamp((u-mass*f.cp*lo)/f.latent,0.,low_vapor);return;}
    for(int i=0;i<36;++i){double mid=(lo+hi)*.5,v=vapor_equilibrium(f,mass,tank_volume,mid);if(energy(f,mass,v,mid)>u)hi=mid;else lo=mid;}t=(lo+hi)*.5;vapor=vapor_equilibrium(f,mass,tank_volume,t);
}
double gas_energy(double invariant,double ullage){return invariant*std::pow(ullage,1-gamma_gas)/(gamma_gas-1);}
void equilibrate_total(const Fluid& f,double mass,double v,double invariant,double total,double& t,double& vapor,double& u){
    if(mass<=1e-12){vapor=0;u=0;t=f.triple;return;}auto combined=[&](double temp,double gas){return energy(f,mass,gas,temp)+gas_energy(invariant,std::max(v*.001,v-(mass-gas)/f.rho));};double low=f.triple,at_floor=vapor_equilibrium(f,mass,v,low);
    if(total<=combined(low,at_floor)){double lo=0,hi=at_floor;for(int i=0;i<40;++i){double mid=(lo+hi)*.5;if(combined(low,mid)>total)hi=mid;else lo=mid;}t=low;vapor=(lo+hi)*.5;u=std::max(0.,total-gas_energy(invariant,std::max(v*.001,v-(mass-vapor)/f.rho)));return;}
    double high=std::max(f.initial*2,(total-gas_energy(invariant,v))/(mass*f.cp));for(int i=0;i<40;++i){double mid=(low+high)*.5,mv=vapor_equilibrium(f,mass,v,mid);if(combined(mid,mv)>total)high=mid;else low=mid;}t=(low+high)*.5;vapor=vapor_equilibrium(f,mass,v,t);u=std::max(0.,total-gas_energy(invariant,std::max(v*.001,v-(mass-vapor)/f.rho)));
}
Vec2d normal_for(const std::string& face){return face=="front"?Vec2d{1,0}:face=="back"?Vec2d{-1,0}:face=="top"?Vec2d{0,1}:Vec2d{0,-1};}
struct Hole {Vec2d at,normal;double area=0;};
// Match the tank in collision.cpp and the shell shader. The contact has
// already been mirrored into physical part coordinates. Ship and part
// rotations are applied later to both the jet and the reaction impulse.
Hole capsule_outlet(Hole hole,double w,double h){
    if(!(w>0.&&h>0.))return hole;
    const double neck=std::min(h*.036,w*.045),length=w-2.*neck;
    const double cap=std::min(h*.24,length*.45),radius=h*.5;
    const double shoulder=length*.5-cap;
    const auto face=hole.normal;
    auto& at=hole.at;
    // Earlier saves and contacts without positionLocalM put the visual scar
    // 6% inboard of a box face. Keep its tangential coordinate and reconstruct
    // the surface in this transient outlet only. Never move the saved scar.
    auto arc=[](double u){return std::sqrt(std::max(0.,1.-u*u));};
    if(face.x!=0.&&std::abs(at.x-face.x*.47*w)<1.e-10*w){
        at.x=face.x*(std::abs(at.y)<=h*.10?w*.5:shoulder+cap*arc(at.y/radius));
    }else if(face.y!=0.&&std::abs(at.y-face.y*.47*h)<1.e-10*h){
        const double u=std::max(0.,std::abs(at.x)-shoulder)/cap;
        at.y=face.y*std::max(h*.10,radius*arc(u));
    }
    // The short rectangular connector has planar sides and an axial end.
    if(std::abs(at.x)>=w*.5-neck*1.5&&std::abs(at.y)<=h*.10+1.e-10*h)
        return hole;
    // The gradient of the elliptical end joins the flat barrel continuously.
    const double dx=at.x-std::clamp(at.x,-shoulder,shoulder);
    const Vec2d gradient{dx/(cap*cap),at.y/(radius*radius)};
    const double magnitude=gradient.length();
    if(magnitude>1.e-12)hole.normal=gradient/magnitude;
    return hole;
}
void clear_empty_flow(Json& p){p["leakKgS"]=p["cppVaporKgS"]=0.;p["cppTankFluid"]["lastJets"]=Json::array();}
void remember_hole(Json& state,Json& site){
    if(!flag(site,"penetrated"))return;
    if(!state.contains("holes"))state["holes"]=Json::array();auto& physical=state["holes"];
    double area=site.contains("flowAreaM2")?number(site,"flowAreaM2"):PI*std::pow(number(site,"radiusM",.002),2);
    Vec2d at{number(site,"x"),number(site,"y")};auto face=text(site,"face","top");if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid tank opening face");Json* selected=nullptr;
    // A visual scar may disappear from the 32-entry drawing history. Its real
    // opening remains in this bounded physical inventory for the tank's life.
    if(site.contains("fluidHoleId"))for(auto& h:physical)if(number(h,"id")==number(site,"fluidHoleId")){selected=&h;break;}
    if(selected){double extra=std::max(0.,area-number(site,"fluidAccountedAreaM2")),old=number(*selected,"areaM2");if(extra>0){(*selected)["x"]=(number(*selected,"x")*old+at.x*extra)/(old+extra);(*selected)["y"]=(number(*selected,"y")*old+at.y*extra)/(old+extra);(*selected)["areaM2"]=old+extra;}site["fluidAccountedAreaM2"]=std::max(area,number(site,"fluidAccountedAreaM2"));return;}
    // Keep a real opening's matching footprint separate from its aggregate
    // flow area: a merged outlet must not become a fictitious enormous hole
    // that swallows every later nearby puncture during de-duplication.
    for(auto& h:physical)if(text(h,"face")==face&&std::hypot(number(h,"matchX",number(h,"x"))-at.x,number(h,"matchY",number(h,"y"))-at.y)<std::max(number(h,"matchRadiusM",.002),std::sqrt(area/PI))*.3){selected=&h;break;}
    if(selected){(*selected)["areaM2"]=std::max(number(*selected,"areaM2"),area);}
    // Once the usual 32 outlets are full, reserve at most one new slot for
    // each previously unrepresented face. Four faces bound the total at 35;
    // a legitimate first opposite-side hole can always be recorded.
    else if(physical.size()<32||std::none_of(physical.begin(),physical.end(),[&](const Json& h){return text(h,"face")==face;})){double id=number(state,"nextHoleId",1);state["nextHoleId"]=id+1;physical.push_back({{"id",id},{"face",face},{"x",at.x},{"y",at.y},{"areaM2",area},{"matchX",at.x},{"matchY",at.y},{"matchRadiusM",std::sqrt(area/PI)}});selected=&physical.back();}
    else{
        // Aggregate only on the same face. The area-weighted outlet preserves
        // the sum of flow, reaction force and its first moment without adding
        // unbounded per-frame work or letting old holes heal.
        double nearest=INFINITY;for(auto& h:physical)if(text(h,"face")==face){double distance=std::hypot(number(h,"x")-at.x,number(h,"y")-at.y);if(distance<nearest){nearest=distance;selected=&h;}}
        if(!selected)throw std::invalid_argument("Invalid tank hole faces");double old=number(*selected,"areaM2");(*selected)["x"]=(number(*selected,"x")*old+at.x*area)/(old+area);(*selected)["y"]=(number(*selected,"y")*old+at.y*area)/(old+area);(*selected)["areaM2"]=old+area;
    }
    // Rounded end caps can have oblique normals. Preserve the contact
    // orientation on the outlet itself when the visual mark ages out.
    if(flag(site,"tankMelt")&&site.contains("normalLocal")&&!selected->contains("outward")){
        const auto& n=site.at("normalLocal");
        (*selected)["outward"]=std::atan2(number(n,"y"),number(n,"x"));
    }
    site["fluidHoleId"]=number(*selected,"id");site["fluidAccountedAreaM2"]=area;
}
void migrate_holes(Json& p){if(!p.contains("cppTankFluid"))return;auto& state=p["cppTankFluid"];if(!state.contains("holes"))state["holes"]=Json::array();if(p.contains("cppImpactSites"))for(auto& site:p["cppImpactSites"])remember_hole(state,site);}
// A peeled, penetrated pressure wall has one aperture shared by the
// structure and the reservoir. The 0.90 axis ratio is the undeformed
// ellipse used by pressure_opening before camera foreshortening. The
// original puncture inventory stays intact for matching and old saves.
void apply_pressure_tears(const Json& p,std::vector<Hole>& outlets){
    const auto zones=p.find("cppSectionDamage");
    if(zones==p.end()||outlets.empty())return;
    bool torn=false;
    for(const auto& zone:*zones){
        if(text(zone,"section")!="tank"||text(zone,"openingKind")!="open"||!flag(zone,"penetrated"))continue;
        const double r=std::min(number(zone,"openingRadiusM"),.40*std::min(number(zone,"rx"),number(zone,"ry")));
        if(!(r>0.))continue;
        const Vec2d contact{number(zone,"x"),number(zone,"y")*(flag(p,"mirrored")?-1.:1.)};
        double distance=std::max(r,number(zone,"radiusM"))+.0001;
        Hole* seat=nullptr;
        for(auto& outlet:outlets){
            const double d=(contact-outlet.at).length();
            if(d<distance){distance=d;seat=&outlet;}
        }
        // A surface scar alone cannot create a leak in a sealed reservoir.
        if(!seat)continue;
        seat->area=std::max(seat->area,.90*PI*r*r);
        torn=true;
    }
    if(!torn||outlets.size()<2)return;
    // Clip overlapping footprints on the local wall in equivalent circular
    // area. Bigger tears take priority. Only partial overlaps need quadrature.
    const auto full=outlets;
    std::vector<double> radii;
    for(const auto& h:full)radii.push_back(std::sqrt(h.area/PI));
    for(size_t i=0;i<full.size();++i){
        const double r=radii[i];
        std::vector<size_t> overlaps;
        for(size_t j=0;j<full.size();++j){
            if(radii[j]<r||(radii[j]==r&&j>=i))continue;
            const double distance=(full[j].at-full[i].at).length();
            if(distance+r<=radii[j]){outlets[i].area=0.;break;}
            if(distance<radii[j]+r)overlaps.push_back(j);
        }
        if(overlaps.empty()||outlets[i].area<=0.)continue;
        // Share the exact intersection between equal neighbours. Keep this
        // local to the pair so unrelated new punctures cannot change recoil.
        if(overlaps.size()==1&&radii[overlaps[0]]==r){
            const size_t j=overlaps[0];
            bool isolated=true;
            for(size_t k=0;k<full.size();++k){
                if(k==i||k==j||radii[k]<r)continue;
                if((full[k].at-full[i].at).length()<r+radii[k]||
                   (full[k].at-full[j].at).length()<r+radii[k]){isolated=false;break;}
            }
            if(isolated){
                const double d=(full[i].at-full[j].at).length();
                const double lens=2*r*r*std::acos(d/(2*r))-.5*d*std::sqrt(std::max(0.,4*r*r-d*d));
                outlets[i].area=outlets[j].area=.5*(full[i].area+full[j].area-lens);
                continue;
            }
        }
        double total=0.,covered=0.;
        std::vector<std::pair<double,double>> intervals;
        for(int sample=0;sample<48;++sample){
            const double x=r*((sample+.5)/24.-1.);
            const double half=std::sqrt(std::max(0.,r*r-x*x));total+=2.*half;
            intervals.clear();
            for(const auto j:overlaps){
                const Vec2d delta=full[j].at-full[i].at;
                const double dx=x-delta.x;
                if(std::abs(dx)>=radii[j])continue;
                const double dy=std::sqrt(std::max(0.,radii[j]*radii[j]-dx*dx));
                intervals.emplace_back(std::max(-half,delta.y-dy),std::min(half,delta.y+dy));
            }
            std::sort(intervals.begin(),intervals.end());
            double edge=-half;
            for(const auto& interval:intervals)if(interval.second>std::max(edge,interval.first)){
                covered+=interval.second-std::max(edge,interval.first);edge=interval.second;
            }
        }
        outlets[i].area*=std::clamp(1.-covered/total,0.,1.);
    }
    outlets.erase(std::remove_if(outlets.begin(),outlets.end(),[](const Hole& h){return h.area<=0.;}),outlets.end());
}
std::vector<Hole> holes(const Json& p,const Json& d,const Fluid& f){
    std::vector<Hole> result;
    if(p.contains("cppTankFluid")){
        const auto& state=p.at("cppTankFluid");
        if(!state.is_object())throw std::invalid_argument("Invalid tank fluid state");
        const bool sphere=d.contains("sphereVariant");
        const bool capsule=!sphere&&text(d,"shape")=="capsule"&&!flag(state,"completeRupture");
        if(auto openings=state.find("holes");openings!=state.end()){
            result.reserve(openings->size());
            for(const auto& h:*openings){
                Hole hole{{number(h,"x"),number(h,"y")},normal_for(text(h,"face","top")),number(h,"areaM2")};
                if(sphere)hole.normal=spherical_outlet_normal(hole.at,hole.normal);
                else if(h.contains("outward")){
                    const double a=number(h,"outward");
                    hole.normal={std::cos(a),std::sin(a)};
                }else if(capsule)hole=capsule_outlet(hole,number(d,"width"),number(d,"height"));
                result.push_back(hole);
            }
            if(sphere&&!flag(state,"completeRupture"))apply_pressure_tears(p,result);
        }
    }
    double legacy_area=p.contains("cppTankFluid")?number(p["cppTankFluid"],"legacyHoleAreaM2"):0;if(result.empty()&&(number(p,"leakKgS")>0||legacy_area>0)){double a=number(p,"leakAngle")-number(p,"angle")+PI;Vec2d n{std::cos(a),std::sin(a)};double area=legacy_area;if(area<=0)area=number(p,"leakKgS")/(f.cd*std::sqrt(2*f.rho*f.pressure));result.push_back({{n.x*number(d,"width")*.45,n.y*number(d,"height")*.45},n,std::max(1e-10,area)});}return result;
}
void publish_jets(Json& p,const std::vector<Hole>& hs,double total_area,double liquid,double vapor,double liquid_speed,double gas_speed,double temperature,double dt){
    auto& state=p["cppTankFluid"];
    static const std::array<std::string,8> keys={"areaM2","liquidKgS","normal","speedMS","temperatureK","vaporKgS","x","y"};
    auto previous=state.find("lastJets");bool reuse=previous!=state.end()&&previous->is_array()&&previous->size()==hs.size();
    if(reuse)for(const auto& jet:*previous){
        if(!jet.is_object()||jet.size()!=keys.size()){reuse=false;break;}
        size_t i=0;for(const auto& field:jet.items())if(field.key()!=keys[i++]){reuse=false;break;}
        if(!reuse)break;const auto& normal=jet["normal"];
        if(!normal.is_object()||normal.size()!=2||!normal.contains("x")||!normal.contains("y")){reuse=false;break;}
    }
    Json replacement=Json::array();size_t index=0;
    for(const auto& h:hs){double share=h.area/std::max(1e-20,total_area),l=liquid*share/dt,v=vapor*share/dt;double speed=(l*liquid_speed+v*gas_speed)/std::max(1e-20,l+v);
        if(reuse){
            auto& jet=(*previous)[index++];const std::array<double,8> values={h.area,l,0.,speed,temperature,v,h.at.x,h.at.y};
            size_t k=0;for(auto& field:jet.items()){if(k==2){field.value()["x"]=h.normal.x;field.value()["y"]=h.normal.y;}else field.value()=values[k];++k;}
        }else replacement.push_back({{"x",h.at.x},{"y",h.at.y},{"normal",{{"x",h.normal.x},{"y",h.normal.y}}},{"areaM2",h.area},{"liquidKgS",l},{"vaporKgS",v},{"speedMS",speed},{"temperatureK",temperature}});
    }
    if(!reuse)state["lastJets"]=std::move(replacement);p["leakKgS"]=(liquid+vapor)/dt;p["cppVaporKgS"]=vapor/dt;
}
void initialize_gas_state(Json& p,const Json& d,const Fluid& f){
    const double mass=std::max(0.,number(p,"fuelKg")),v=volume(d,f),r=gas_constant/f.molar,gamma=1+r/f.cp;double t=std::clamp(number(p,"temperatureK",f.initial),3.,20000.);
    if(p.contains("cppTankFluid")){
        auto& state=p["cppTankFluid"];if(text(state,"fuelId")!=text(p,"fuelId")||!flag(state,"gaseous")){if(mass>1e-9||number(state,"accountedMassKg")>1e-9)throw std::invalid_argument("Cannot replace a wet breached tank's propellant");p.erase("cppTankFluid");initialize_gas_state(p,d,f);return;}
        const double before=number(state,"accountedMassKg",mass),old_volume=number(state,"tankVolumeM3",v);double u=number(state,"fluidEnergyJ",before*f.cp*t);t=number(state,"fluidTemperatureK",t);
        if(mass<before){double next=before>0?std::max(mass*f.cp*3,u*std::pow(mass/before,gamma)):0;state["withdrawnKg"]=number(state,"withdrawnKg")+before-mass;state["withdrawnEnergyJ"]=number(state,"withdrawnEnergyJ")+u-next;u=next;}else if(mass>before){double added=(mass-before)*f.cp*f.initial;state["replenishedKg"]=number(state,"replenishedKg")+mass-before;state["replenishedEnergyJ"]=number(state,"replenishedEnergyJ")+added;u+=added;}
        if(std::abs(v-old_volume)>1e-12){double next=std::max(mass*f.cp*3,u*std::pow(old_volume/v,gamma-1));state["refitWorkJ"]=number(state,"refitWorkJ")+next-u;u=next;}
        t=mass>1e-12?std::max(3.,u/(mass*f.cp)):3.;state["accountedMassKg"]=mass;state["tankVolumeM3"]=v;state["vaporKg"]=mass;state["fluidTemperatureK"]=t;state["fluidEnergyJ"]=state["storedEnergyJ"]=u;state["pressurePa"]=mass*r*t/v;migrate_holes(p);if(mass<=1e-9)clear_empty_flow(p);return;
    }
    const double u=mass*f.cp*t;p["cppTankFluid"]={{"version",1},{"fuelId",text(p,"fuelId")},{"model","finite well-mixed ideal-gas blowdown; effective dense-gas storage, not a real-gas EOS"},{"parameterSource","game-closure"},{"cryogenic",false},{"gaseous",true},{"fluidTemperatureK",t},{"pressurePa",mass*r*t/v},{"vaporKg",mass},{"initialMassKg",mass},{"accountedMassKg",mass},{"initialUllageM3",v},{"tankVolumeM3",v},{"pressureInvariant",0.},{"fluidEnergyJ",u},{"initialEnergyJ",u},{"storedEnergyJ",u},{"ventedEnergyJ",0.},{"jetKineticEnergyJ",0.},{"wallHeatJ",0.},{"ventedLiquidKg",0.},{"ventedVaporKg",0.},{"withdrawnKg",0.},{"withdrawnEnergyJ",0.},{"refitWorkJ",0.},{"holeAreaM2",0.},{"lastJets",Json::array()}};migrate_holes(p);if(mass<=1e-9)clear_empty_flow(p);
}
TankVenting advance_gas_venting(Json& p,const Json& d,const Fluid& f,const std::vector<Hole>& hs,double dt){
    TankVenting out;auto& state=p["cppTankFluid"];double area=0;for(const auto& h:hs)area+=h.area;state["holeAreaM2"]=area;
    double mass=std::max(0.,number(p,"fuelKg")),u=number(state,"fluidEnergyJ"),t=number(state,"fluidTemperatureK",f.initial),heat=0,vented=0,energy_out=0,kinetic=0,momentum=0;const double v=volume(d,f),r=gas_constant/f.molar,gamma=1+r/f.cp,shell_capacity=std::max(1.,number(d,"dryMassKg")*number(d,"heatCapacityJKgK",700)),wall=number(p,"temperatureK",f.initial),shell_area=std::max(.01,2*number(d,"width")*number(d,"height"));
    const int steps=std::clamp(int(std::ceil(dt/.02)),1,64);const double h=dt/steps;
    for(int i=0;i<steps&&mass>1e-12;++i){double q=f.conductance*shell_area*(wall-t)*h;q=std::clamp(q,-std::max(0.,u-mass*f.cp*3),std::max(0.,shell_capacity*(wall-3)-heat));u+=q;heat+=q;t=std::max(3.,u/(mass*f.cp));double pressure=mass*r*t/v,rate=f.cd*area*pressure*std::sqrt(gamma/(r*t))*std::pow(2/(gamma+1),(gamma+1)/(2*(gamma-1))),dm=std::min(mass,rate*h),next_mass=std::max(0.,mass-dm),next_u=next_mass>0?std::max(next_mass*f.cp*3,u*std::pow(next_mass/mass,gamma)):0,exported=u-next_u;double speed=std::sqrt(gamma*r*t*2/(gamma+1)),ke=std::min(exported,.5*dm*speed*speed);speed=dm>0?std::sqrt(2*ke/dm):0;vented+=dm;energy_out+=exported;kinetic+=ke;momentum+=dm*speed;mass=next_mass;u=next_u;t=mass>1e-12?std::max(3.,u/(mass*f.cp)):3.;}
    out.lost_kg=out.vapor_lost_kg=vented;out.cooling_j=heat;for(const auto& h:hs){auto impulse=h.normal*(-momentum*h.area/std::max(1e-20,area));out.impulse_local_ns=out.impulse_local_ns+impulse;out.local_torque_ns+=h.at.x*impulse.y-h.at.y*impulse.x;}out.impulse_ns=out.impulse_local_ns.length();p["fuelKg"]=mass;state["accountedMassKg"]=mass;state["vaporKg"]=mass;state["fluidTemperatureK"]=t;state["fluidEnergyJ"]=state["storedEnergyJ"]=u;state["pressurePa"]=mass*r*t/v;state["ventedVaporKg"]=number(state,"ventedVaporKg")+vented;state["ventedEnergyJ"]=number(state,"ventedEnergyJ")+energy_out;state["jetKineticEnergyJ"]=number(state,"jetKineticEnergyJ")+kinetic;state["wallHeatJ"]=number(state,"wallHeatJ")+heat;publish_jets(p,hs,area,0,vented,0,vented>0?momentum/vented:0,t,dt);if(mass<=1e-9)clear_empty_flow(p);return out;
}
}
bool tank_has_opening(const Json& p){if(number(p,"leakKgS")>0)return true;if(p.contains("cppTankFluid")){const auto& state=p["cppTankFluid"];if(!state.is_object())(void)state.value("holes",Json::array());auto hs=state.find("holes");if((hs!=state.end()&&!hs->empty())||number(state,"legacyHoleAreaM2")>0)return true;}if(!p.is_object())(void)p.value("cppImpactSites",Json::array());auto scars=p.find("cppImpactSites");if(scars!=p.end())for(const auto& s:*scars)if(flag(s,"penetrated"))return true;return false;}
static void initialize_tank_fluid_known(const Catalog& c,Json& p,const Json& d,const Fluid& f){
    if(f.gaseous){initialize_gas_state(p,d,f);return;}if(p.contains("cppTankFluid")){
        auto& state=p["cppTankFluid"];double mass=std::max(0.,number(p,"fuelKg")),before=number(state,"accountedMassKg",mass),old_volume=number(state,"tankVolumeM3",volume(d,f)),new_volume=volume(d,f);if(text(state,"fuelId",text(p,"fuelId"))!=text(p,"fuelId")){if(std::max(mass,before)>1e-9)throw std::invalid_argument("Cannot change the fuel of a wet breached tank");p.erase("cppTankFluid");initialize_tank_fluid_known(c,p,d,f);return;}
        migrate_holes(p);if(mass<=1e-9)clear_empty_flow(p);if(std::abs(mass-before)<=1e-12&&std::abs(new_volume-old_volume)<=1e-12)return;double t=number(state,"fluidTemperatureK",f.initial),mv=std::clamp(number(state,"vaporKg"),0.,before),invariant=number(state,"pressureInvariant"),old_ullage=std::max(old_volume*.001,old_volume-(before-mv)/f.rho),old_gas=gas_energy(invariant,old_ullage),u=number(state,"fluidEnergyJ"),transfer=0;
        if(mass<before){double amount=before-mass,gas=std::max(0.,amount-(before-mv));transfer=amount*f.cp*t+gas*f.latent;mv=std::max(0.,mv-gas);u=std::max(0.,u-transfer);state["withdrawnKg"]=number(state,"withdrawnKg")+amount;}else if(mass>before){transfer=-(mass-before)*f.cp*t;u-=transfer;state["replenishedKg"]=number(state,"replenishedKg")+mass-before;}
        equilibrate(f,mass,old_volume,u,t,mv);double ullage=std::max(old_volume*.001,old_volume-(mass-mv)/f.rho),gas_now=gas_energy(invariant,ullage);transfer+=old_gas-gas_now;if(mass<before)state["withdrawnEnergyJ"]=number(state,"withdrawnEnergyJ")+transfer;else if(mass>before)state["replenishedEnergyJ"]=number(state,"replenishedEnergyJ")-transfer;
        if(std::abs(new_volume-old_volume)>1e-12){double changed_ullage=std::max(new_volume*.001,new_volume-(mass-mv)/f.rho),work=gas_energy(invariant,changed_ullage)-gas_now;double total=u+gas_now+work;state["refitWorkJ"]=number(state,"refitWorkJ")+work;equilibrate_total(f,mass,new_volume,invariant,total,t,mv,u);state["tankVolumeM3"]=new_volume;ullage=std::max(new_volume*.001,new_volume-(mass-mv)/f.rho);gas_now=gas_energy(invariant,ullage);}
        state["vaporKg"]=mv;state["accountedMassKg"]=mass;state["fluidEnergyJ"]=u;state["fluidTemperatureK"]=t;state["storedEnergyJ"]=u+gas_now;state["pressurePa"]=invariant/std::pow(ullage,gamma_gas)+(phase_change(f)?mv*(gas_constant/f.molar)*t/ullage:0);return;
    }double mass=std::max(0.,number(p,"fuelKg")),v=volume(d,f),t=std::clamp(number(p,"tankFluidTemperatureK",phase_change(f)?f.initial:number(p,"temperatureK",f.initial)),phase_change(f)?f.triple:3.,20000.),mv=vapor_equilibrium(f,mass,v,t),ullage=std::max(v*.001,v-(mass-mv)/f.rho);double pressure=mass>0?std::clamp(number(p,"tankStoragePressurePa",f.pressure),1.,1e8):0,pv=phase_change(f)?mv*(gas_constant/f.molar)*t/ullage:0,pg=std::max(0.,pressure-pv),invariant=pg*std::pow(ullage,gamma_gas),u=energy(f,mass,mv,t),eg=pg*ullage/(gamma_gas-1);
    p["cppTankFluid"]={{"version",1},{"fuelId",text(p,"fuelId")},{"model","well-mixed liquid/ullage; game closure coefficients"},{"parameterSource","game-assumption"},{"cryogenic",f.cryo},{"fluidTemperatureK",t},{"pressurePa",pg+pv},{"vaporKg",mv},{"initialMassKg",mass},{"accountedMassKg",mass},{"initialUllageM3",ullage},{"tankVolumeM3",v},{"pressureInvariant",invariant},{"fluidEnergyJ",u},{"initialEnergyJ",u+eg},{"storedEnergyJ",u+eg},{"ventedEnergyJ",0.},{"jetKineticEnergyJ",0.},{"wallHeatJ",0.},{"ventedLiquidKg",0.},{"ventedVaporKg",0.},{"withdrawnKg",0.},{"withdrawnEnergyJ",0.},{"refitWorkJ",0.},{"holeAreaM2",0.},{"lastJets",Json::array()}};if(f.volatile_liquid)p["cppTankFluid"]["volatile"]=true;
    p["cppTankFluid"]["legacyHoleAreaM2"]=number(p,"leakKgS")>0?number(p,"leakKgS")/(f.cd*std::sqrt(2*f.rho*f.pressure)):0;
    migrate_holes(p);if(mass<=1e-9)clear_empty_flow(p);
    for(auto key:{"cppFlashRemainingKg","cppFlashInitialKg","cppFlashStartS"})p.erase(key);
}
void initialize_tank_fluid(const Catalog& c,Json& p,const Json& d){
    if(text(d,"category")!="tank")return;const auto fluid=properties(c,p);initialize_tank_fluid_known(c,p,d,fluid);
    // A paused old save can still show the last step's axial jet. Refresh
    // only its geometry, without spending fuel or advancing the simulation.
    if(text(d,"shape")!="capsule"||d.contains("sphereVariant"))return;
    auto& state=p.at("cppTankFluid");
    auto jets=state.find("lastJets"),openings=state.find("holes");
    if(jets==state.end()||!jets->is_array()||jets->empty()||openings==state.end()||
       openings->size()!=jets->size()||flag(state,"completeRupture"))return;
    for(size_t i=0;i<jets->size();++i){
        const auto& h=openings->at(i);
        if(h.contains("outward"))continue;
        auto& jet=jets->at(i);
        const auto outlet=capsule_outlet({{number(h,"x"),number(h,"y")},normal_for(text(h,"face","top"))},
                                         number(d,"width"),number(d,"height"));
        jet["x"]=outlet.at.x;jet["y"]=outlet.at.y;
        jet["normal"]={{"x",outlet.normal.x},{"y",outlet.normal.y}};
    }
}
void record_tank_puncture(const Catalog& c,Json& p,const Json& d,Json& site,const Json& hit,double incident){
    if(text(d,"category")!="tank"||!flag(site,"penetrated")||flag(hit,"armorOnly"))return;const auto f=properties(c,p);initialize_tank_fluid_known(c,p,d,f);double base=PI*std::pow(number(site,"radiusM",.002),2),fill=std::clamp(number(p,"fuelKg")/std::max(1.,number(d,"capacityKg")),0.,1.);site["flowAreaM2"]=std::max(base,number(site,"flowAreaM2"));auto kind=text(hit,"kind","impact");
    // A bounded wall-tearing work model, not an HRAM shock-wave solver. Only
    // energy actually lost by this penetrating impact may drive extra rupture.
    double deposited=std::max(0.,number(hit,"depositedEnergyJ",number(hit,"bodyDamageEnergyJ",incident-number(site,"residualJ")))),coupled=std::min(incident,deposited)*.18*fill;double threshold=std::max(100.,number(d,"coreDryMassKg",number(d,"dryMassKg"))*2),last=number(site,"hramLastTimeS",-1);bool fresh=number(hit,"timeS")!=last;
    if(!f.gaseous&&(kind=="impact"||kind=="collision")&&fill>0&&coupled>threshold&&fresh){double work=std::max(10000.,number(d,"tankRuptureWorkJm2",60000.)),extra=(coupled-threshold)/work,limit=std::max(base,std::min(number(d,"width")*number(d,"height")*.25,PI*std::pow(std::min(99.,std::min(number(d,"width"),number(d,"height"))*.45),2)));site["flowAreaM2"]=std::min(limit,number(site,"flowAreaM2")+extra);site["hramAbsorbedJ"]=number(site,"hramAbsorbedJ")+coupled;site["hramLastTimeS"]=number(hit,"timeS");p["cppTankFluid"]["hramDamageJ"]=number(p["cppTankFluid"],"hramDamageJ")+coupled;site["radiusM"]=std::max(number(site,"radiusM"),std::sqrt(number(site,"flowAreaM2")/PI));}
    remember_hole(p["cppTankFluid"],site);
    double initial_area=number(site,"flowAreaM2");
    if(d.contains("sphereVariant")&&p.contains("cppSectionDamage")){
        initial_area=0.;for(const auto& outlet:holes(p,d,f))initial_area+=outlet.area;
        p["cppTankFluid"]["holeAreaM2"]=initial_area;
    }
    double initial_rate=f.cd*initial_area*std::sqrt(2*f.rho*number(p["cppTankFluid"],"pressurePa"));if(f.gaseous){double r=gas_constant/f.molar,gamma=1+r/f.cp,t=number(p["cppTankFluid"],"fluidTemperatureK",f.initial);initial_rate=f.cd*initial_area*number(p["cppTankFluid"],"pressurePa")*std::sqrt(gamma/(r*t))*std::pow(2/(gamma+1),(gamma+1)/(2*(gamma-1)));}p["leakKgS"]=number(p,"fuelKg")>1e-9?std::max(number(p,"leakKgS"),initial_rate):0.;
}
TankVenting advance_tank_venting(const Catalog& c,Json& p,const Json& d,double dt,bool infinite){
    TankVenting out;if(!(dt>0)||!std::isfinite(dt)||text(d,"category")!="tank")return out;const auto f=properties(c,p);initialize_tank_fluid_known(c,p,d,f);auto hs=holes(p,d,f);auto& state=p["cppTankFluid"];double mass=std::max(0.,number(p,"fuelKg"));if(hs.empty()||mass<=1e-12){p["leakKgS"]=p["cppVaporKgS"]=0.;state["lastJets"]=Json::array();return out;}
    if(infinite){Json copy=p;out=advance_tank_venting(c,copy,d,dt,false);auto after=copy["cppTankFluid"];for(auto key:{"lastJets","ventedLiquidKg","ventedVaporKg","ventedEnergyJ","jetKineticEnergyJ","wallHeatJ","holeAreaM2"})state[key]=after[key];state["replenishedKg"]=number(state,"replenishedKg")+out.lost_kg;state["replenishedEnergyJ"]=number(state,"replenishedEnergyJ")+number(state,"storedEnergyJ")-number(after,"storedEnergyJ");p["leakKgS"]=number(copy,"leakKgS");p["cppVaporKgS"]=number(copy,"cppVaporKgS");return out;}
    if(f.gaseous)return advance_gas_venting(p,d,f,hs,dt);
    double v=volume(d,f),mv=std::clamp(number(state,"vaporKg"),0.,mass),t=number(state,"fluidTemperatureK",f.initial),u=number(state,"fluidEnergyJ",energy(f,mass,mv,t)),accounted=number(state,"accountedMassKg",mass),invariant=number(state,"pressureInvariant");
    // Engine consumption is an external liquid withdrawal, not evaporation and
    // not a fresh pressure reservoir. Refit never recreates lost fluid.
    if(mass<accounted){double removed=accounted-mass,liquid_before=std::max(0.,accounted-mv),vapor_removed=std::max(0.,removed-liquid_before),withdrawn=removed*f.cp*t+vapor_removed*f.latent;mv=std::max(0.,mv-vapor_removed);u=std::max(0.,u-withdrawn);state["withdrawnKg"]=number(state,"withdrawnKg")+removed;state["withdrawnEnergyJ"]=number(state,"withdrawnEnergyJ")+withdrawn;}
    double area=0;for(const auto& h:hs)area+=h.area;state["holeAreaM2"]=area;double liquid_out=0,vapor_out=0,liquid_momentum=0,gas_momentum=0,heat=0,vented_energy=0,jet_energy=0,shell_temperature=number(p,"temperatureK",285),shell_capacity=std::max(1.,number(d,"dryMassKg")*number(d,"heatCapacityJKgK",700));int steps=phase_change(f)?std::clamp(int(std::ceil(dt/.02)),1,8192):1;double step=dt/steps;
    for(int k=0;k<steps&&mass>1e-12;++k){double ullage=std::max(v*.001,v-(mass-mv)/f.rho),pg=invariant/std::pow(ullage,gamma_gas),pv=phase_change(f)?mv*(gas_constant/f.molar)*t/ullage:0,pressure=pg+pv,eg=pg*ullage/(gamma_gas-1),dl=0,dv=0,lv=0,gv=0,q=0;
        if(!phase_change(f)){double power=1+gamma_gas*.5,next=std::pow(std::pow(ullage,power)+power*f.cd*area*std::sqrt(2*invariant/f.rho)*step,1/power);next=std::min(v,next);dl=next>=v?mass:std::min(mass,f.rho*std::max(0.,next-ullage));double eg_after=invariant/std::pow(next,gamma_gas)*next/(gamma_gas-1),work=std::max(0.,eg-eg_after);lv=dl>0?std::sqrt(2*work/dl):0;u=std::max(0.,u-dl*f.cp*t);vented_energy+=dl*f.cp*t+work;jet_energy+=work;mass-=dl;
        }else{
            double liquid=std::max(0.,mass-mv),wet=std::pow(std::clamp(liquid/(f.rho*v),0.,1.),.6);dl=std::min(liquid,f.cd*area*wet*std::sqrt(2*f.rho*std::max(0.,pressure))*step);double r=gas_constant/f.molar,gas_density=mv/ullage;gv=std::sqrt(std::max(0.,gamma_gas*r*t));dv=std::min(mv,f.cd*area*(1-wet)*gas_density*gv*.579*step);
            double surface=std::max(.01,2*number(d,"width")*number(d,"height")+PI*std::pow(number(d,"height"),2)/2),conductance=flag(p,"cppFluidRemnant")?0:f.conductance;if(text(p,"tankMaterial")=="aluminum-foil"||text(p,"tankMaterial")=="gold-foil")conductance*=.12;double raw=conductance*surface*(shell_temperature-t)*step,positive_limit=std::min(shell_capacity,mass*f.cp)*std::max(0.,shell_temperature-t)*.1,negative_limit=std::min(shell_capacity,mass*f.cp)*std::max(0.,t-f.triple)*.1;q=std::clamp(raw,-negative_limit,positive_limit);heat+=q;shell_temperature-=q/shell_capacity;
            double available=u+eg+q;auto pressure_work=[&](double factor){return std::max(0.,eg-gas_energy(invariant,ullage+factor*dl/f.rho))+pv*factor*dl/f.rho;};auto discharged_energy=[&](double factor){return factor*(dl*f.cp*t+dv*(f.cp*t+f.latent))+pressure_work(factor);};auto floor_energy=[&](double factor){double next_mass=std::max(0.,mass-factor*(dl+dv));return next_mass*f.cp*f.triple+gas_energy(invariant,std::max(v*.001,v-next_mass/f.rho));};double factor=1;if(available-discharged_energy(1)<floor_energy(1)-1e-10){double lo=0,hi=1;for(int i=0;i<36;++i){double mid=(lo+hi)*.5;if(available-discharged_energy(mid)>=floor_energy(mid))lo=mid;else hi=mid;}factor=lo;}double liquid_ke=pressure_work(factor),outflow=discharged_energy(factor);dl*=factor;dv*=factor;
            // Liquid pressure work and the native vapor's stagnation enthalpy
            // provide explicit KE budgets. Flash vapor inherits its parent
            // liquid velocity; it is never awarded an extra sonic impulse.
            double gas_ke=std::min(.5*dv*gv*gv,dv*f.cp*std::max(0.,t-3.));lv=dl>0?std::sqrt(2*liquid_ke/dl):0;gv=dv>0?std::sqrt(2*gas_ke/dv):0;jet_energy+=liquid_ke+gas_ke;vented_energy+=outflow;double next_mass=std::max(0.,mass-dl-dv),retained=available-outflow;double outgoing_t=t;mass=next_mass;
            if(mass<=1e-12){vented_energy+=std::max(0.,retained-gas_energy(invariant,v));u=0;mv=0;t=f.triple;}else equilibrate_total(f,mass,v,invariant,retained,t,mv,u);
            double quality=std::clamp(f.cp*std::max(0.,outgoing_t-f.triple)/f.latent,0.,.85),flash=dl*quality,native_vapor=dv;dl-=flash;dv+=flash;gv=dv>0?(native_vapor*gv+flash*lv)/dv:0;
        }
        liquid_out+=dl;vapor_out+=dv;liquid_momentum+=dl*lv;gas_momentum+=dv*gv;
    }
    out.liquid_lost_kg=liquid_out;out.vapor_lost_kg=vapor_out;out.lost_kg=liquid_out+vapor_out;out.cooling_j=heat;double impulse=liquid_momentum+gas_momentum;for(const auto& h:hs){auto reaction=h.normal*(-impulse*h.area/area);out.impulse_local_ns=out.impulse_local_ns+reaction;out.local_torque_ns+=h.at.x*reaction.y-h.at.y*reaction.x;}out.impulse_ns=out.impulse_local_ns.length();p["fuelKg"]=std::max(0.,mass);state["vaporKg"]=std::clamp(mv,0.,mass);state["fluidTemperatureK"]=t;state["fluidEnergyJ"]=u;state["accountedMassKg"]=mass;state["ventedLiquidKg"]=number(state,"ventedLiquidKg")+liquid_out;state["ventedVaporKg"]=number(state,"ventedVaporKg")+vapor_out;state["wallHeatJ"]=number(state,"wallHeatJ")+heat;state["ventedEnergyJ"]=number(state,"ventedEnergyJ")+vented_energy;state["jetKineticEnergyJ"]=number(state,"jetKineticEnergyJ")+jet_energy;double ullage=std::max(v*.001,v-(mass-mv)/f.rho),pg=invariant/std::pow(ullage,gamma_gas);state["pressurePa"]=pg+(phase_change(f)?mv*(gas_constant/f.molar)*t/ullage:0);state["storedEnergyJ"]=u+pg*ullage/(gamma_gas-1);publish_jets(p,hs,area,liquid_out,vapor_out,liquid_out>0?liquid_momentum/liquid_out:0,vapor_out>0?gas_momentum/vapor_out:0,phase_change(f)?f.triple:t,dt);if(mass<=1e-9){p["leakKgS"]=p["cppVaporKgS"]=0.;state["lastJets"]=Json::array();}return out;
}
void validate_tank_fluid_state(const Json& p){
    if(!p.contains("cppTankFluid"))return;const auto& s=p["cppTankFluid"];if(!s.is_object()||number(s,"version")!=1||!s.contains("cryogenic")||!s["cryogenic"].is_boolean())throw std::invalid_argument("Invalid tank fluid state");if(s.contains("volatile")&&!s["volatile"].is_boolean())throw std::invalid_argument("Invalid volatile tank state");auto finite=[&](const Json& j,const char* key,double lo,double hi){if(!j.contains(key)||!j[key].is_number()||!std::isfinite(number(j,key))||number(j,key)<lo||number(j,key)>hi)throw std::invalid_argument(std::string("Invalid tank fluid ")+key);};for(auto key:{"pressurePa","vaporKg","initialMassKg","accountedMassKg","initialUllageM3","tankVolumeM3","pressureInvariant","fluidEnergyJ","initialEnergyJ","storedEnergyJ","ventedEnergyJ","ventedLiquidKg","ventedVaporKg","withdrawnKg","withdrawnEnergyJ","holeAreaM2"})finite(s,key,0,1e30);finite(s,"fluidTemperatureK",3,20000);finite(s,"wallHeatJ",-1e30,1e30);if(number(s,"vaporKg")>number(p,"fuelKg")+1e-7)throw std::invalid_argument("Tank vapor exceeds total fuel");if(!s.contains("lastJets")||!s["lastJets"].is_array()||s["lastJets"].size()>35)throw std::invalid_argument("Invalid tank jets");for(const auto& jet:s["lastJets"]){for(auto key:{"areaM2","liquidKgS","vaporKgS","speedMS"})finite(jet,key,0,1e20);finite(jet,"temperatureK",3,20000);finite(jet,"x",-10000,10000);finite(jet,"y",-10000,10000);if(!jet.contains("normal"))throw std::invalid_argument("Missing tank jet normal");finite(jet["normal"],"x",-1.00001,1.00001);finite(jet["normal"],"y",-1.00001,1.00001);}
    if(s.contains("holes")){if(!s["holes"].is_array()||s["holes"].size()>35)throw std::invalid_argument("Invalid persistent tank openings");for(const auto& h:s["holes"]){finite(h,"id",1,1e30);finite(h,"x",-10000,10000);finite(h,"y",-10000,10000);finite(h,"areaM2",1e-20,1e12);auto face=text(h,"face");if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid tank opening face");for(auto key:{"matchX","matchY"})if(h.contains(key))finite(h,key,-10000,10000);if(h.contains("matchRadiusM"))finite(h,"matchRadiusM",0,10000);if(h.contains("outward"))finite(h,"outward",-PI,PI);}}
    for(auto key:{"jetKineticEnergyJ","replenishedKg","replenishedEnergyJ","legacyHoleAreaM2","hramDamageJ"})if(s.contains(key))finite(s,key,0,1e30);if(s.contains("refitWorkJ"))finite(s,"refitWorkJ",-1e30,1e30);
}
void strip_tank_fluid_state(Json& p){for(auto key:{"cppTankFluid","cppFluidRemnant","cppFluidTransferred","tankFluidTemperatureK","tankStoragePressurePa","cppFlashRemainingKg","cppFlashInitialKg","cppFlashStartS","cppVaporKgS"})p.erase(key);}
}
