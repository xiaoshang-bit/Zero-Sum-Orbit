#include "damage_effects.hpp"
#include "reactor.hpp"
#include "rtg.hpp"
#include <map>
#include <stdexcept>
namespace moonflight {
namespace {
double lobe(double nm,double center,double left,double right){double v=(nm-center)*(nm<center?left:right);return std::exp(-v*v/2);}
std::array<double,3> xyz(int temperature){
    thread_local std::map<int,std::array<double,3>> cache;auto found=cache.find(temperature);if(found!=cache.end())return found->second;
    std::array<double,3> value{};if(temperature>0)for(int i=0;i<=80;++i){double nm=380+i*5,w=nm*1e-9,exponent=.014387768775039337/(w*temperature),light=exponent>700?0:1.1910429723971884e-16/(std::pow(w,5)*std::expm1(exponent))*(i==0||i==80?.5:1)*5e-9;value[0]+=light*(.362*lobe(nm,442,.0624,.0374)+1.056*lobe(nm,599.8,.0264,.0323)-.065*lobe(nm,501.1,.049,.0382));value[1]+=light*(.821*lobe(nm,568.8,.0213,.0247)+.286*lobe(nm,530.9,.0613,.0322));value[2]+=light*(1.217*lobe(nm,437,.0845,.0278)+.681*lobe(nm,459,.0385,.0725));}
    cache.emplace(temperature,value);return value;
}
}
ThermalEmission thermal_emission(double temperature,double emissivity){
    ThermalEmission out;if(!std::isfinite(temperature)||!std::isfinite(emissivity))return out;temperature=std::clamp(temperature,3.,20000.);if(temperature<680||emissivity<=0)return out;
    int low=int(temperature/10)*10;double fraction=(temperature-low)/10;auto a=xyz(low),b=xyz(low+10);std::array<double,3> p{};for(int i=0;i<3;++i)p[i]=(a[i]+(b[i]-a[i])*fraction)*std::clamp(emissivity,0.,1.);
    std::array<double,3> linear={std::max(0.,3.2406*p[0]-1.5372*p[1]-.4986*p[2]),std::max(0.,-.9689*p[0]+1.8758*p[1]+.0415*p[2]),std::max(0.,.0557*p[0]-.204*p[1]+1.057*p[2])};double peak=std::max({linear[0],linear[1],linear[2],1e-100});for(int i=0;i<3;++i){double v=linear[i]/peak;out.rgb[i]=std::round(255*(v<=.0031308?v*12.92:1.055*std::pow(v,1/2.4)-.055))/255;}
    out.intensity=std::pow(-std::expm1(-683*p[1]/.6),.38);out.visible=out.intensity>1/1024.;if(!out.visible)out.intensity=0;return out;
}
ThermalEmission panel_thermal_emission(double temperature,double emissivity){
    if(temperature>=680)return thermal_emission(temperature,emissivity);ThermalEmission out;if(!std::isfinite(temperature)||!std::isfinite(emissivity)||temperature<=600||emissivity<=0)return out;
    int low=int(temperature/10)*10;double fraction=(temperature-low)/10;auto a=xyz(low),b=xyz(low+10);std::array<double,3> p{};for(int i=0;i<3;++i)p[i]=(a[i]+(b[i]-a[i])*fraction)*std::clamp(emissivity,0.,1.);
    std::array<double,3> linear={std::max(0.,3.2406*p[0]-1.5372*p[1]-.4986*p[2]),std::max(0.,-.9689*p[0]+1.8758*p[1]+.0415*p[2]),std::max(0.,.0557*p[0]-.204*p[1]+1.057*p[2])};double peak=std::max({linear[0],linear[1],linear[2],1e-100});for(int i=0;i<3;++i){double v=linear[i]/peak;out.rgb[i]=std::round(255*(v<=.0031308?v*12.92:1.055*std::pow(v,1/2.4)-.055))/255;}
    // No orange artist tint or 800 K brightness floor: visible luminance still
    // follows the integrated blackbody spectrum. Only the onset is softened.
    double onset=std::clamp((temperature-600)/40.,0.,1.);out.intensity=std::pow(-std::expm1(-683*p[1]/.6),.38)*onset*onset*(3-2*onset);out.visible=out.intensity>1/1024.;if(!out.visible)out.intensity=0;return out;
}
Json with_impact_kinematics(Json contact,State body,const Json& part,const Json& mass,Vec2d normal,Vec2d incoming){
    auto cm=mass.value("com",Json::object());auto offset=rotate(Vec2d{number(part,"x")-number(cm,"x"),number(part,"y")-number(cm,"y")},body.theta);
    State birth=body;birth.x+=offset.x/1000;birth.y+=offset.y/1000;birth.vx-=body.omega*offset.y/1000;birth.vy+=body.omega*offset.x/1000;birth.theta+=number(part,"angle");
    normal=rotate(normal,-birth.theta);incoming=rotate(incoming,-birth.theta);double length=normal.length();if(length>1e-12)normal=normal/length;
    contact["birthState"]=state_to_json(birth);contact["normalLocal"]={{"x",normal.x},{"y",normal.y}};contact["relativeVelocityLocalMS"]={{"x",incoming.x},{"y",incoming.y}};return contact;
}
ImpactEjecta impact_ejecta_particles(const Json& site,uint32_t seed,int limit){
    ImpactEjecta out;if(limit<=0)return out;auto mechanical=text(site,"kind","impact")!="laser";
    double incident=std::max(0.,number(site,"incidentJ",number(site,"energyJ"))),residual=std::clamp(number(site,"residualJ"),0.,incident);
    out.energy_budget_j=std::max(0.,number(site,"visualEjectaEnergyJ",mechanical?.01*incident:0));out.effective_mass_kg=std::max(1e-9,number(site,"effectiveEjectaMassKg",.0001));
    if(out.energy_budget_j<=0)return out;
    auto read=[](const Json& j){return Vec2d{number(j,"x"),number(j,"y")};};Vec2d normal=read(site.value("normalLocal",Json::object()));auto face=text(site,"face","front");if(normal.length()<1e-10)normal=face=="front"?Vec2d{1,0}:face=="back"?Vec2d{-1,0}:face=="top"?Vec2d{0,1}:Vec2d{0,-1};normal=normal/normal.length();
    Vec2d incoming=read(site.value("relativeVelocityLocalMS",Json::object()));if(incoming.length()<1e-9)incoming=normal*-1;auto tangent=incoming-normal*incoming.dot(normal);double grazing=tangent.length()/std::max(1e-9,incoming.length());
    auto unit=[](Vec2d v){return v/std::max(1e-12,v.length());};auto random=[&](){seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return double(seed)/4294967296.;};if(!seed)seed=0x9e3779b9;
    int count=std::clamp(limit,1,48);bool through=flag(site,"penetrated")&&residual>0;Vec2d origin{number(site,"x"),number(site,"y")},exit=read(site.value("exitPositionM",Json{{"x",origin.x},{"y",origin.y}}));double total_weight=0;
    for(int i=0;i<count;++i){bool back=through&&i>=count*2/3;auto direction=back?unit(incoming):unit(normal*(1.1-.6*grazing)+unit(tangent)*(1.8*grazing));double spread=back?.25:.42-.18*grazing;direction=rotate(direction,(random()-.5)*2*spread);if(!back&&direction.dot(normal)<.02)direction=unit(direction+normal*(.03-direction.dot(normal)));
        double size=.25+std::pow(random(),2)*1.75,mass=size*size*size;ImpactEjectaParticle p;p.backface=back;p.local_position_m=back?exit:origin;p.ejection_ms=direction*((.45+random())/std::sqrt(size));p.mass_kg=mass;p.radius_m=.0004*size;p.lifetime_s=.35+1.1*random();p.temperature_k=number(site,"temperatureK",285);out.particles.push_back(p);total_weight+=mass;
    }
    double raw_energy=0;for(auto& p:out.particles){p.mass_kg*=out.effective_mass_kg/total_weight;raw_energy+=.5*p.mass_kg*p.ejection_ms.dot(p.ejection_ms);}
    // Macroscopic glowing spall cannot launch at >10 km/s on mega-joule KKV hits
    // (which otherwise teleported 200+ m off-screen in a single frame); cap RMS
    // display spray speed so sparks radiate visibly around the struck hull while
    // keeping full thermal share for particle incandescence.
    const double kinetic_budget=std::min(out.energy_budget_j,.5*out.effective_mass_kg*48.*48.);
    double scale=raw_energy>0?std::sqrt(kinetic_budget/raw_energy):0;
    for(auto& p:out.particles){p.ejection_ms=p.ejection_ms*scale;double energy=.5*p.mass_kg*p.ejection_ms.dot(p.ejection_ms);out.energy_j+=energy;double thermal_j=std::max(energy,out.energy_budget_j*(p.mass_kg/std::max(1e-12,out.effective_mass_kg)));p.temperature_k=std::clamp(p.temperature_k+std::min(1500.,thermal_j/std::max(1e-12,p.mass_kg*650)*.04),285.,2400.);p.radius_m=std::clamp(std::cbrt(p.mass_kg/(2700*4*PI/3)),.0001,.012);}
    return out;
}
State impact_ejecta_state(const Json& site,const ImpactEjectaParticle& particle,double absolute_time){
    State state=state_from_json(site.value("birthState",Json::object()));double age=std::max(0.,absolute_time-state.t);auto arm=rotate(particle.local_position_m,state.theta),eject=rotate(particle.ejection_ms,state.theta);state.x+=arm.x/1000;state.y+=arm.y/1000;state.vx+=(eject.x-state.omega*arm.y)/1000;state.vy+=(eject.y+state.omega*arm.x)/1000;
    auto acceleration=gravity(state.x,state.y,state.t);state.x+=state.vx*age+.5*acceleration.x*age*age;state.y+=state.vy*age+.5*acceleration.y*age*age;state.vx+=acceleration.x*age;state.vy+=acceleration.y*age;state.theta=std::atan2(state.vy,state.vx);state.omega=0;state.t=absolute_time;return state;
}
Json destruction_cloud(const Json& part,const Json& definition,State birth){
    const auto category=text(definition,"category");double visible=0,medium=0,pressure=0,speed=0;std::string kind;
    if(category=="tank"&&part.contains("cppTankFluid")){
        const auto& fluid=part["cppTankFluid"];if(!flag(fluid,"cryogenic"))return nullptr;
        medium=std::max(0.,number(part,"fuelKg"));double liquid=std::max(0.,medium-number(fluid,"vaporKg"));pressure=std::max(0.,number(fluid,"pressurePa"));
        // Only entrained liquid/solid particles scatter white light. Neither
        // hydrogen nor oxygen gas is assigned an opaque white smoke material.
        visible=std::min(medium,liquid*.035);kind="cryogenic-droplets";
        double available=std::max(0.,number(fluid,"storedEnergyJ"));speed=std::clamp(std::sqrt(2*available/std::max(1e-12,medium))*.025,2.,85.);
    }else if(category=="crew"){
        double temperature=std::clamp(number(part,"temperatureK",293.15),250.,340.),volume=std::max(0.,number(definition,"crewVolumeM3"));pressure=std::max(0.,number(part,"pressureKPa",101.3))*1000;
        medium=pressure*volume/(287.05*temperature);double humidity=std::clamp(number(part,"relativeHumidity",.4),0.,1.),celsius=temperature-273.15,saturation=610.94*std::exp(17.625*celsius/(celsius+243.04));
        // Cabin humidity is a finite display inventory, not extra physical gas
        // or a damage impulse. The pressure-limited water fraction can freeze
        // during expansion; a previously evacuated or dry cabin has no fog.
        double water_partial=std::min(pressure,humidity*saturation*std::clamp(pressure/101325.,0.,1.));visible=std::min(medium*.04,water_partial*volume/(461.5*temperature));kind="cabin-ice-crystals";
        speed=std::clamp(std::sqrt(1.4*287.05*temperature)*.12,2.,55.);
    }
    if(!(visible>1e-9)||!(medium>1e-9)||!(pressure>1)||!std::isfinite(visible+medium+pressure+speed))return nullptr;
    double vented=part.contains("cppTankFluid")?number(part["cppTankFluid"],"ventedLiquidKg")+number(part["cppTankFluid"],"ventedVaporKg"):0.;
    return {{"version",1},{"displayOnly",true},{"kind",kind},{"birthState",state_to_json(birth)},{"mediumKg",medium},{"scatterKg",visible},{"previouslyVentedKg",vented},{"pressurePa",pressure},{"expansionMS",speed},{"initialRadiusM",std::max(.05,std::min(number(definition,"width"),number(definition,"height"))*.30)},{"lifetimeS",2.8}};
}
State destruction_cloud_state(const Json& cloud,double absolute_time){
    State state=state_from_json(cloud.at("birthState"));double age=std::max(0.,absolute_time-state.t);auto acceleration=gravity(state.x,state.y,state.t);state.x+=state.vx*age+.5*acceleration.x*age*age;state.y+=state.vy*age+.5*acceleration.y*age*age;state.vx+=acceleration.x*age;state.vy+=acceleration.y*age;state.t=absolute_time;state.omega=0;return state;
}
void strip_fragment_emitters(Json& source){
    // The source describes a solid shard's surface, not a second intact
    // pressure vessel, battery or tank. Keep the real scars for its artwork.
    strip_tank_fluid_state(source);for(auto key:{"cppDestructionCloud","cppDebrisSpawned","leakKgS","pressureLeakKPaS","cppFlashStartS","cppFlashInitialKg","cppFlashRemainingKg","cppVaporKgS"})source.erase(key);
    source["pressureKPa"]=0.;source["thermalRunaway"]=false;source["electronicsFailed"]=true;if(source.contains("fuelKg"))source["fuelKg"]=0.;if(source.contains("chargeWh"))source["chargeWh"]=0.;
}
void rupture_tank_remnant(const Catalog& catalog,Json& part,const Json& definition){
    initialize_tank_fluid(catalog,part,definition);if(!part.contains("cppTankFluid"))return;auto& fluid=part["cppTankFluid"];if(flag(fluid,"completeRupture"))return;
    // The shell is gone. A historical pinhole cannot remain an invisible
    // pressure nozzle. Four opposed wide openings model finite rapid release
    // with zero net artificial jet reaction; all old energy/mass ledgers stay.
    double width=number(definition,"width"),height=number(definition,"height"),area=std::max(.001,2*width*height+PI*height*height/2)/4,id=number(fluid,"nextHoleId",1);Json openings=Json::array();
    for(const auto& face:{"front","back","top","bottom"}){double x=std::string(face)=="front"?width/2:std::string(face)=="back"?-width/2:0,y=std::string(face)=="top"?height/2:std::string(face)=="bottom"?-height/2:0;openings.push_back({{"id",id++},{"face",face},{"x",x},{"y",y},{"areaM2",area},{"matchX",x},{"matchY",y},{"matchRadiusM",std::sqrt(area/PI)}});}
    fluid["holes"]=std::move(openings);fluid["nextHoleId"]=id;fluid["legacyHoleAreaM2"]=0.;fluid["lastJets"]=Json::array();fluid["completeRupture"]=true;
    // Do not remigrate old visual punctures into the already open reservoir.
    if(part.contains("cppImpactSites"))for(auto& site:part["cppImpactSites"])if(flag(site,"penetrated")){site["fluidHoleId"]=number(fluid["holes"][0],"id");site["fluidAccountedAreaM2"]=std::max(number(site,"flowAreaM2"),PI*std::pow(number(site,"radiusM",.002),2));}
}
void record_surface_impact(Catalog& c,Json& p,const Json& hit,double energy,double residual){
    if(!(energy>0)||!std::isfinite(energy)||!std::isfinite(residual))return;const auto& d=c.definition(p);auto face=text(hit,"face","front");double w=number(d,"width"),h=number(d,"height"),at=number(hit,"atM",0),radius=std::clamp(number(hit,"diameterM",std::sqrt(std::max(0.,number(hit,"areaM2",.0001))/PI)*2)/2,.002,std::max(.002,std::min(w,h)*.30));
    bool penetration=!flag(hit,"armorOnly")&&residual>number(d,"hp",100)*15;
    double x=face=="front"?w/2:face=="back"?-w/2:std::clamp(at,-w/2,w/2),y=face=="top"?h/2:face=="bottom"?-h/2:std::clamp(at,-h/2,h/2);
    // Bring the mark slightly onto the visible surface, retaining its true face.
    if(face=="front"||face=="back")x*=.94;else y*=.94;
    if(!p.contains("cppImpactSites"))p["cppImpactSites"]=Json::array();auto& sites=p["cppImpactSites"];Json* site=nullptr;for(auto& q:sites)if(text(q,"face")==face&&std::hypot(number(q,"x")-x,number(q,"y")-y)<std::max(radius,number(q,"radiusM"))){site=&q;break;}
    if(!site){if(sites.size()>=32)sites.erase(sites.begin());sites.push_back({{"face",face},{"x",x},{"y",y},{"radiusM",radius},{"penetrated",false},{"energyJ",0}});site=&sites.back();}
    
    (*site)["radiusM"]=std::max(radius,number(*site,"radiusM"));(*site)["penetrated"]=flag(*site,"penetrated")||penetration;(*site)["energyJ"]=std::min(1e16,number(*site,"energyJ")+energy);(*site)["kind"]=text(hit,"kind","impact");(*site)["timeS"]=number(hit,"timeS",0);
    (*site)["face"]=face;(*site)["incidentJ"]=energy;(*site)["residualJ"]=std::clamp(residual,0.,energy);(*site)["temperatureK"]=number(p,"temperatureK",285);(*site)["normalLocal"]=hit.value("normalLocal",Json{{"x",face=="front"?1.:face=="back"?-1.:0.},{"y",face=="top"?1.:face=="bottom"?-1.:0.}});if(hit.contains("relativeVelocityLocalMS"))(*site)["relativeVelocityLocalMS"]=hit["relativeVelocityLocalMS"];if(hit.contains("birthState"))(*site)["birthState"]=hit["birthState"];
    bool mechanical=text(hit,"kind","impact")=="impact"||text(hit,"kind")=="collision";(*site)["visualEjectaEnergyJ"]=mechanical?.01*energy:0.;(*site)["breakupEnergyBudgetJ"]=mechanical?.03*energy:0.;(*site)["effectiveEjectaMassKg"]=std::clamp(number(d,"dryMassKg")*.00002,1e-6,.05);
    Vec2d incoming{number((*site).value("relativeVelocityLocalMS",Json::object()),"x"),number((*site).value("relativeVelocityLocalMS",Json::object()),"y")};if(incoming.length()<1e-10)incoming={face=="front"?-1.:face=="back"?1.:0.,face=="top"?-1.:face=="bottom"?1.:0.};incoming=incoming/incoming.length();double exit_distance=INFINITY;for(int axis=0;axis<2;++axis){double v=axis?incoming.y:incoming.x,pos=axis?y:x,half=axis?h/2:w/2;if(std::abs(v)>1e-12){double t=((v>0?half:-half)-pos)/v;if(t>1e-8)exit_distance=std::min(exit_distance,t);}}if(!std::isfinite(exit_distance))exit_distance=0;(*site)["exitPositionM"]={{"x",x+incoming.x*exit_distance},{"y",y+incoming.y*exit_distance}};
    p["cppDamageSerial"]=int64_t(number(p,"cppDamageSerial"))+1;p["cppLastImpactS"]=number(hit,"timeS",0);p["lastDamageEnergyJ"]=energy;p["lastDamageKind"]=text(hit,"kind","impact");
    if(flag(*site,"penetrated")&&text(d,"category")=="tank")record_tank_puncture(c,p,d,*site,hit,energy);
    if(penetration){
        reactor_shutdown(p,d,"penetrated",true);
        // A punctured cell vents and catches fire even when the hit also destroys the
        // part: the short happens first, the shard cloud follows.
        if(number(d,"capacityWh")>0){p["electronicsFailed"]=true;p["chargeWh"]=0.0;p["thermalRunaway"]=true;p["temperatureK"]=std::max(number(p,"temperatureK",285.),550.);}
        if(!flag(p,"destroyed")){
            // Existing leakAngle stores the REACTION direction. Vapor travels opposite.
            p["breached"]=true;p["leakAngle"]=number(p,"angle")+(face=="front"?0:face=="back"?PI:face=="top"?PI/2:-PI/2)+PI;auto category=text(d,"category");
            
            if(category=="crew")p["pressureLeakKPaS"]=std::max(number(p,"pressureLeakKPaS"),std::clamp(radius*radius*1600,.25,8.));
        }
    }
}
void validate_damage_visual_state(const Json& p){
    validate_reactor_state(p);validate_rtg_state(p);
    validate_tank_fluid_state(p);
    if(p.contains("cppDestructionCloud")){
        const auto& cloud=p["cppDestructionCloud"];if(!cloud.is_object()||number(cloud,"version")!=1||!flag(cloud,"displayOnly")||(text(cloud,"kind")!="cryogenic-droplets"&&text(cloud,"kind")!="cabin-ice-crystals"))throw std::invalid_argument("Invalid destruction cloud");
        for(auto key:{"mediumKg","scatterKg","pressurePa","expansionMS","initialRadiusM","lifetimeS"})if(!cloud.contains(key)||!cloud[key].is_number()||!std::isfinite(number(cloud,key))||number(cloud,key)<=0||number(cloud,key)>1e12)throw std::invalid_argument("Invalid destruction cloud quantity");
        if(number(cloud,"scatterKg")>number(cloud,"mediumKg")||number(cloud,"lifetimeS")>3||number(cloud,"expansionMS")>100)throw std::invalid_argument("Invalid destruction cloud budget");
        if(cloud.contains("previouslyVentedKg")&&(!cloud["previouslyVentedKg"].is_number()||!std::isfinite(number(cloud,"previouslyVentedKg"))||number(cloud,"previouslyVentedKg")<0))throw std::invalid_argument("Invalid previous cloud discharge");
        if(!cloud.contains("birthState")||!cloud["birthState"].is_object())throw std::invalid_argument("Missing destruction cloud birth");for(auto key:{"x","y","vx","vy","theta","omega","t"})if(!cloud["birthState"].contains(key)||!cloud["birthState"][key].is_number()||!std::isfinite(number(cloud["birthState"],key)))throw std::invalid_argument("Invalid destruction cloud birth");
    }
    auto finite=[](const Json& j,const char* field,double low,double high){if(!j.contains(field)||!j[field].is_number()||!std::isfinite(number(j,field))||number(j,field)<low||number(j,field)>high)throw std::invalid_argument("Invalid damage visual state");};
    for(auto field:{"cppPulseAbsorbedJ","cppPulseTimeS","cppPulseTemperatureK"})if(p.contains(field))finite(p,field,std::string(field)=="cppPulseTemperatureK"?3.:0.,std::string(field)=="cppPulseTemperatureK"?20000.:1e24);
    if(p.contains("cppPulseFace")){const auto face=text(p,"cppPulseFace");if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid radiation pulse face");}
    if(p.contains("cppImpactSites")){if(!p["cppImpactSites"].is_array()||p["cppImpactSites"].size()>32)throw std::invalid_argument("Too many impact sites");for(const auto& s:p["cppImpactSites"]){finite(s,"x",-10000,10000);finite(s,"y",-10000,10000);finite(s,"radiusM",.00001,100);if(!s.value("penetrated",Json(false)).is_boolean())throw std::invalid_argument("Invalid penetration flag");for(auto field:{"incidentJ","residualJ","visualEjectaEnergyJ","breakupEnergyBudgetJ","effectiveEjectaMassKg"})if(s.contains(field))finite(s,field,0,1e20);for(auto field:{"normalLocal","relativeVelocityLocalMS","exitPositionM"})if(s.contains(field)){finite(s[field],"x",-1e12,1e12);finite(s[field],"y",-1e12,1e12);}if(s.contains("birthState"))for(auto field:{"x","y","vx","vy","theta","omega","t"})finite(s["birthState"],field,-1e15,1e15);}}
    for(auto field:{"cppFlashRemainingKg","cppFlashInitialKg","cppVaporKgS"})if(p.contains(field))finite(p,field,0,1e12);
    // Positive density weights can produce extremely light edge tiles. They
    // are valid generated fragments; saving must not discard their artwork or
    // mass. Zero, negative, non-finite and excessive masses remain invalid.
    if(flag(p,"cppFragment")){finite(p,"fragmentMassKg",0.,1e12);if(!(number(p,"fragmentMassKg")>0.))throw std::invalid_argument("Invalid fragment mass");finite(p,"fragmentRadiusM",.0001,1000);if(!p.contains("fragmentPolygon")||!p["fragmentPolygon"].is_array()||p["fragmentPolygon"].size()<3||p["fragmentPolygon"].size()>128)throw std::invalid_argument("Invalid fragment polygon");for(const auto& q:p["fragmentPolygon"]){finite(q,"x",-1000,1000);finite(q,"y",-1000,1000);}}
}
}
