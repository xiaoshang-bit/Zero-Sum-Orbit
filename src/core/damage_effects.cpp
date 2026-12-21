#include "damage_effects.hpp"
#include "reactor.hpp"
#include "fusion_damage.hpp"
#include "pressure_opening.hpp"
#include "armor_frame.hpp"
#include "truss_geometry.hpp"
#include "truss_loading.hpp"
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
namespace {
Vec2d section_contact(const Json& p,const Json& d,const Json& hit){
    const auto face=text(hit,"face","front");
    const double w=number(d,"width")*.5,h=number(d,"height")*.5;
    const auto at=number(hit,"atM");
    Vec2d v{face=="front"?w:face=="back"?-w:at,face=="top"?h:face=="bottom"?-h:at};
    if(flag(p,"mirrored"))v.y=-v.y;
    if(auto it=hit.find("positionLocalM");it!=hit.end()&&it->is_object())
        v={number(*it,"x",v.x),number(*it,"y",v.y)};
    return {std::clamp(v.x,-w,w),std::clamp(v.y,-h,h)};
}
bool member_target(const Json& d){
    const auto style=text(d,"trussVariant");
    return style=="giant"||style=="adapter";
}
}
bool local_part_damage(Catalog& c,Json& p,const Json& hit,double fraction,bool through,bool* opened){
    if(flag(p,"cppFragment")||flag(p,"destroyed")||flag(hit,"armorOnly"))return false;
    const auto& d=c.definition(p);
    const bool frame=member_target(d);
    if(!frame&&!d.contains("sphereVariant")&&!d.contains("fusionVariant"))return false;
    if(!(fraction>0.)||!std::isfinite(fraction))return true;
    const double hp=std::max(1.,number(d,"hp",100)),w=number(d,"width"),h=number(d,"height");
    const Vec2d point=section_contact(p,d,hit);
    // The common HP bar reflects lost structure. A local hit cannot remove the
    // rest of a ship-sized component, even when its incident load is enormous.
    double loss=0.;
    if(frame){
        // A point contact (including a collision) still affects a single bar.
        // Mirror the local motion just once, like positionLocalM in the caller.
        Vec2d travel{};
        double tolerance=text(hit,"kind")=="laser"?.0003:0.;
        if(text(hit,"kind")=="impact" && hit.contains("positionLocalM")){
            tolerance=std::clamp(.5*number(hit,"diameterM"),0.,.05*std::min(w,h));
            // A live projectile has reached this strip only. Its next sweep
            // tests the remaining material after the local cut. Only offline
            // whole-path fixtures supply a direction without a flight clock.
            if(flag(hit,"sweptMember"))tolerance=.0003;
            else if(through){
                const auto v=hit.find("relativeVelocityLocalMS");
                if(v!=hit.end() && v->is_object())
                    travel={number(*v,"x"),number(*v,"y")*(flag(p,"mirrored")?-1.:1.)};
            }
        }
        const double member_loss=(flag(hit,"sweptMember")||hit.contains("depositedEnergyJ"))?
            truss_member_load(p,d,hit,point,tolerance,fraction):fraction;
        if(damage_truss_member(p,w,h,point,member_loss,travel,tolerance)){
            p["cppTrussSplitPending"]=true;
            if(p.contains("cppTrussContact"))p["cppTrussContact"]["severed"]=true;
            loss=std::min(.04,member_loss);
        }
    }else{
        const double radius=std::clamp(number(hit,"diameterM",2*std::sqrt(std::max(0.,number(hit,"areaM2",.0001))/PI))*.5,.002,.3*std::min(w,h));
        const bool tank=d.contains("sphereVariant");
        const bool measured=d.contains("fusionVariant")&&hit.contains("positionLocalM")&&hit.contains("depositedEnergyJ");
        if(measured){
            const double work=number(hit,"depositedEnergyJ");
            if(!(work>0.)||!std::isfinite(work))return true;
            // Only the work left here can damage the engine. The projectile
            // may still carry most of its energy to the next member.
            fraction=std::min(fraction,work/std::max(250.,number(d,"coreDryMassKg",number(d,"dryMassKg",1))*45.));
        }
        const bool perforated=damage_propulsion_section(c,p,point,fraction,through,radius,number(hit,"timeS"),text(hit,"kind","impact"),measured?&hit:nullptr);
        if(opened)*opened=perforated;
        loss=std::min(tank?.075:.11,fraction);
    }
    const double before=number(p,"health",hp);
    p["health"]=std::min(before,std::max(hp*.01,before-hp*loss));
    return true;
}
// A capsule skin keeps its own local thermal wear. The opening and the
// finite reservoir use the same site ID, including after save/load. The
// empirical wear curve is in game units, independent of view scale.
void apply_capsule_heat(Catalog& c,Json& p,Vec2d at,Vec2d normal,double fraction,double radius,double now){
    if(!(fraction>0.)||!std::isfinite(fraction)||!(radius>0.)||!std::isfinite(radius)||
       flag(p,"destroyed")||flag(p,"cppFragment"))return;
    const auto& d=c.definition(p);
    if(text(d,"category")!="tank"||text(d,"shape")!="capsule"||d.contains("sphereVariant"))return;
    const double w=number(d,"width"),h=number(d,"height");
    const double limit=std::min(99.,.18*std::min(w,h));
    if(limit<.002||!std::isfinite(at.length())||!std::isfinite(normal.length()))return;
    at.x=std::clamp(at.x,-w*.5,w*.5);
    at.y=std::clamp(at.y,-h*.5,h*.5);
    if(normal.length()<1.e-9)normal=at.length()>1.e-9?at:Vec2d{0.,1.};
    normal=normal/normal.length();
    const char* face=std::abs(normal.x)>std::abs(normal.y)?
        (normal.x>0.?"front":"back"):(normal.y>0.?"top":"bottom");
    radius=std::clamp(radius,.002,limit);
    if(!p.contains("cppImpactSites"))p["cppImpactSites"]=Json::array();
    auto& sites=p["cppImpactSites"];
    Json* selected=nullptr;
    double best=INFINITY;
    for(auto& mark:sites){
        if(!flag(mark,"tankMelt"))continue;
        const double distance=std::hypot(number(mark,"x")-at.x,number(mark,"y")-at.y);
        const double reach=std::max({radius,number(mark,"heatRadiusM"),number(mark,"radiusM")});
        // Once a hole reaches its size limit the rim is still solid.
        // A displaced, partly clipped spot must be able to erode that rim.
        if(number(mark,"meltWear")>=.30 && distance>radius &&
           distance+radius>number(mark,"radiusM"))continue;
        if(distance<=reach&&distance<best){selected=&mark;best=distance;}
    }
    if(!selected){
        // Evict a cold superficial mark first. Vented holes persist separately
        // in cppTankFluid even if the drawing history reaches its 32-site cap.
        if(sites.size()>=32){
            auto old=std::min_element(sites.begin(),sites.end(),[](const Json& a,const Json& b){
                if(flag(a,"penetrated")!=flag(b,"penetrated"))return !flag(a,"penetrated");
                return number(a,"timeS")<number(b,"timeS");
            });
            sites.erase(old);
        }
        sites.push_back({{"kind","laser"},{"tankMelt",true},{"face",face},{"x",at.x},{"y",at.y},
                         {"normalLocal",{{"x",normal.x},{"y",normal.y}}},{"penetrated",false}});
        selected=&sites.back();
    }
    auto& site=*selected;
    const bool was_open=flag(site,"penetrated");
    const double before=was_open?number(site,"radiusM"):0.;
    const double footprint=std::max(number(site,"heatRadiusM"),radius);
    // Same onset as a local tank section. Once the nearby skin is gone,
    // reheating the empty centre consumes no more structural health.
    constexpr double onset=.06,full=.30;
    const double wear=std::min(full,number(site,"meltWear")+fraction);
    const bool open=was_open||wear>=onset-1.e-12;
    const double spread=std::clamp((wear-onset)/(full-onset),0.,1.);
    const double opening=std::clamp(footprint*std::sqrt(.0625+6.1875*spread),.0005,limit);
    site["meltWear"]=wear;
    site["heatRadiusM"]=footprint;
    site["timeS"]=now;
    site["temperatureK"]=number(p,"laserSurfaceTemperatureK",number(p,"temperatureK",285.));
    site["penetrated"]=open;
    site["radiusM"]=open?std::max(before,opening):footprint;
    p["cppLastImpactS"]=now;
    p["lastDamageKind"]="laser";
    if(!open||opening<=before)return;
    if(!was_open)site["openedAtS"]=now;
    p["cppDamageSerial"]=int64_t(number(p,"cppDamageSerial"))+1;
    const double hp=number(d,"hp",100.),old_hp=number(p,"health",hp);
    const double lost=PI*(opening*opening-before*before)/(w*h);
    p["health"]=std::min(old_hp,std::max(hp*.01,old_hp-hp*lost));
    p["breached"]=true;
    p["leakAngle"]=number(p,"angle")+std::atan2(normal.y,normal.x)+PI;
    // Growth replaces the existing flow area. Never debit fuel here.
    site["flowAreaM2"]=PI*opening*opening;
    record_tank_puncture(c,p,d,site,site,0.);
}
void record_surface_impact(Catalog& c,Json& p,const Json& hit,double energy,double residual){
    if(!(energy>0)||!std::isfinite(energy)||!std::isfinite(residual))return;const auto& d=c.definition(p);auto face=text(hit,"face","front");double w=number(d,"width"),h=number(d,"height"),at=number(hit,"atM",0),radius=std::clamp(number(hit,"diameterM",std::sqrt(std::max(0.,number(hit,"areaM2",.0001))/PI)*2)/2,.002,std::max(.002,std::min(w,h)*.30));
    const double contact_work=number(hit,"fusionContactWorkJ",number(hit,"trussContactWorkJ",number(d,"hp",100)*15));
    bool penetration=!flag(hit,"armorOnly")&&(residual>contact_work||flag(hit,"sectionOpened"));
    if(d.contains("fusionVariant")&&(hit.contains("depositedEnergyJ")||text(hit,"kind")=="laser"))
        penetration=!flag(hit,"armorOnly")&&flag(hit,"sectionOpened");
    double x=face=="front"?w/2:face=="back"?-w/2:std::clamp(at,-w/2,w/2),y=face=="top"?h/2:face=="bottom"?-h/2:std::clamp(at,-h/2,h/2);
    // Bring the mark slightly onto the visible surface, retaining its true face.
    const bool located_plate=is_armor_frame(p)&&hit.contains("positionLocalM");
    const bool located_capsule=text(d,"category")=="tank"&&text(d,"shape")=="capsule"&&hit.contains("positionLocalM");
    if(located_plate||located_capsule||member_target(d)||d.contains("sphereVariant")||d.contains("fusionVariant")){
        auto pos=section_contact(p,d,hit);
        x=pos.x;y=flag(p,"mirrored")?-pos.y:pos.y;
        // Abrasion must not punch through every overlapping bar of an open frame.
        if(member_target(d)){penetration=false;radius=std::min(radius,std::min(w,h)*.009);}
    }else if(face=="front"||face=="back")x*=.94;else y*=.94;
    // Import old plate contacts before the bounded effects queue rotates.
    if(located_plate)preserve_legacy_frame_openings(p);
    if(!p.contains("cppImpactSites"))p["cppImpactSites"]=Json::array();auto& sites=p["cppImpactSites"];Json* site=nullptr;for(auto& q:sites)if(!flag(q,"tankMelt")&&text(q,"face")==face&&std::hypot(number(q,"x")-x,number(q,"y")-y)<std::max(radius,number(q,"radiusM"))){site=&q;break;}
    if(!site){if(sites.size()>=32)sites.erase(sites.begin());sites.push_back({{"face",face},{"x",x},{"y",y},{"radiusM",radius},{"penetrated",false},{"energyJ",0}});site=&sites.back();}
    
    (*site)["radiusM"]=std::max(radius,number(*site,"radiusM"));(*site)["penetrated"]=flag(*site,"penetrated")||penetration;(*site)["energyJ"]=std::min(1e16,number(*site,"energyJ")+energy);(*site)["kind"]=text(hit,"kind","impact");(*site)["timeS"]=number(hit,"timeS",0);
    if(located_plate)(*site)["frameLocal"]=true;
    (*site)["face"]=face;(*site)["incidentJ"]=energy;(*site)["residualJ"]=std::clamp(residual,0.,energy);(*site)["temperatureK"]=located_plate&&text(hit,"kind")=="laser"?number(p,"laserSurfaceTemperatureK",number(p,"temperatureK",285)):number(p,"temperatureK",285);(*site)["normalLocal"]=hit.value("normalLocal",Json{{"x",face=="front"?1.:face=="back"?-1.:0.},{"y",face=="top"?1.:face=="bottom"?-1.:0.}});if(hit.contains("relativeVelocityLocalMS"))(*site)["relativeVelocityLocalMS"]=hit["relativeVelocityLocalMS"];if(hit.contains("birthState"))(*site)["birthState"]=hit["birthState"];
    const bool mechanical=text(hit,"kind","impact")=="impact"||text(hit,"kind")=="collision";
    // Most of the incident energy can still be travelling with the projectile.
    // Budget chips at this member from the work it actually absorbed.
    const bool structural=member_target(d)||d.contains("fusionVariant");
    const bool measured=structural&&mechanical&&hit.contains("depositedEnergyJ");
    const double work=measured?std::clamp(number(hit,"depositedEnergyJ"),0.,energy):energy;
    if(measured)(*site)["depositedEnergyJ"]=work;
    else if(structural)site->erase("depositedEnergyJ");
    (*site)["visualEjectaEnergyJ"]=mechanical?.01*work:0.;
    (*site)["breakupEnergyBudgetJ"]=mechanical?.03*work:0.;
    (*site)["effectiveEjectaMassKg"]=std::clamp(number(d,"dryMassKg")*.00002,1e-6,.05);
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
    if(auto it=p.find("cppSectionDamage");it!=p.end()){
        if(!it->is_array()||it->size()>32)throw std::invalid_argument("Invalid propulsion damage list");
        for(const auto& mark:*it){
            if(!mark.is_object()||!mark.contains("penetrated")||!mark["penetrated"].is_boolean())
                throw std::invalid_argument("Invalid compartment damage");
            auto section=text(mark,"section");
            if(section!="tank"&&section!="vessel"&&section!="feed"&&section!="frame"&&
               section!="coil"&&section!="core"&&section!="nozzle"&&section!="mount")
                throw std::invalid_argument("Unknown damaged compartment");
            finite(mark,"index",0,section=="coil"?14:section=="vessel"?2:0);
            if(number(mark,"index")!=std::floor(number(mark,"index")))throw std::invalid_argument("Invalid section index");
            for(auto key:{"x","y","cx","cy"})finite(mark,key,-10000,10000);
            for(auto key:{"rx","ry","radiusM"})finite(mark,key,0,10000);
            for(auto key:{"lostKg","leakKgS","bufferKg","initialBufferKg","bufferSeconds"})
                if(mark.contains(key))finite(mark,key,0,1e12);
            finite(mark,"damage",0,1);
            if(mark.contains("breachWear"))finite(mark,"breachWear",0,1);
            if(mark.contains("openingRadiusM"))finite(mark,"openingRadiusM",0.,10000.);
            if(mark.contains("openedAtS"))finite(mark,"openedAtS",-1e20,1e20);
            if(mark.contains("lastMeltS"))finite(mark,"lastMeltS",-1e20,1e20);
            if(auto cuts=mark.find("frameCuts");cuts!=mark.end()){
                const double rx=number(mark,"rx"),ry=number(mark,"ry");
                if(!cuts->is_array()||cuts->size()>pressure_cut_limit||
                   !flag(mark,"penetrated")||(section!="vessel"&&section!="tank")||std::min(rx,ry)<1.e-5)
                    throw std::invalid_argument("Invalid internal frame cuts");
                for(const auto& cut:*cuts){
                    finite(cut,"x",-20000.,20000.);
                    finite(cut,"y",-20000.,20000.);
                    finite(cut,"radiusM",1.e-6,.4*std::min(rx,ry));
                    if(std::hypot((number(cut,"x")-number(mark,"cx"))/rx,
                                  (number(cut,"y")-number(mark,"cy"))/ry)>1.001)
                        throw std::invalid_argument("Frame cut outside pressure vessel");
                }
            }
            if(mark.contains("openingKind")){
                const auto type=text(mark,"openingKind");
                if(type!="surface"&&type!="pierce"&&type!="open"&&type!="melt")
                    throw std::invalid_argument("Invalid section opening");
            }
        }
    }
    for(auto field:{"cppPulseAbsorbedJ","cppPulseTimeS","cppPulseTemperatureK"})if(p.contains(field))finite(p,field,std::string(field)=="cppPulseTemperatureK"?3.:0.,std::string(field)=="cppPulseTemperatureK"?20000.:1e24);
    if(p.contains("cppPulseFace")){const auto face=text(p,"cppPulseFace");if(face!="front"&&face!="back"&&face!="top"&&face!="bottom")throw std::invalid_argument("Invalid radiation pulse face");}
    if(auto cuts=p.find("cppFrameOpenings");cuts!=p.end()){
        if(!is_armor_frame(p)||!cuts->is_array()||cuts->size()>armor_opening_limit)
            throw std::invalid_argument("Invalid plate opening list");
        for(const auto& cut:*cuts){
            if(!cut.is_object()||!flag(cut,"frameLocal")||!flag(cut,"penetrated")||
               !cut.contains("frameLost")||!cut.at("frameLost").is_boolean()||
               (text(cut,"kind")!="impact"&&text(cut,"kind")!="laser"))
                throw std::invalid_argument("Invalid local plate opening");
            finite(cut,"x",-10000.,10000.);finite(cut,"y",-10000.,10000.);
            finite(cut,"radiusM",.00001,100.);finite(cut,"layersLost",0.,8.);
            if(number(cut,"layersLost")!=std::floor(number(cut,"layersLost"))||
               (!flag(cut,"frameLost")&&number(cut,"layersLost")==0.))
                throw std::invalid_argument("Invalid plate opening depth");
        }
    }
    if(auto sites=p.find("cppImpactSites");sites!=p.end()&&sites->is_array()){
        for(const auto& site:*sites)if(site.contains("tankMelt")){
            if(!site.at("tankMelt").is_boolean()||!flag(site,"tankMelt")||text(site,"kind")!="laser")
                throw std::invalid_argument("Invalid capsule thermal mark");
            finite(site,"meltWear",0.,.30);
            finite(site,"heatRadiusM",.002,100.);
            finite(site,"timeS",-1e15,1e15);
            finite(site,"temperatureK",0.,1e8);
        }
    }
    if(p.contains("cppImpactSites")){if(!p["cppImpactSites"].is_array()||p["cppImpactSites"].size()>32)throw std::invalid_argument("Too many impact sites");for(const auto& s:p["cppImpactSites"]){finite(s,"x",-10000,10000);finite(s,"y",-10000,10000);finite(s,"radiusM",.00001,100);if(!s.value("penetrated",Json(false)).is_boolean())throw std::invalid_argument("Invalid penetration flag");for(auto field:{"incidentJ","residualJ","visualEjectaEnergyJ","breakupEnergyBudgetJ","effectiveEjectaMassKg"})if(s.contains(field))finite(s,field,0,1e20);for(auto field:{"normalLocal","relativeVelocityLocalMS","exitPositionM"})if(s.contains(field)){finite(s[field],"x",-1e12,1e12);finite(s[field],"y",-1e12,1e12);}if(s.contains("birthState"))for(auto field:{"x","y","vx","vy","theta","omega","t"})finite(s["birthState"],field,-1e15,1e15);}}
    for(auto field:{"cppFlashRemainingKg","cppFlashInitialKg","cppVaporKgS"})if(p.contains(field))finite(p,field,0,1e12);
    // Positive density weights can produce extremely light edge tiles. They
    // are valid generated fragments; saving must not discard their artwork or
    // mass. Zero, negative, non-finite and excessive masses remain invalid.
    if(flag(p,"cppFragment")){finite(p,"fragmentMassKg",0.,1e12);if(!(number(p,"fragmentMassKg")>0.))throw std::invalid_argument("Invalid fragment mass");finite(p,"fragmentRadiusM",.0001,1000);if(!p.contains("fragmentPolygon")||!p["fragmentPolygon"].is_array()||p["fragmentPolygon"].size()<3||p["fragmentPolygon"].size()>128)throw std::invalid_argument("Invalid fragment polygon");for(const auto& q:p["fragmentPolygon"]){finite(q,"x",-1000,1000);finite(q,"y",-1000,1000);}}
}
}
