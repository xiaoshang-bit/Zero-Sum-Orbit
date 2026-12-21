#include "fusion_selftest.hpp"
#include "blueprint_design.hpp"
#include "fusion_geometry.hpp"
#include "fusion_structure.hpp"
#include "fusion_damage.hpp"
#include "damage_effects.hpp"
#include "pressure_opening.hpp"
#include "simulation.hpp"
#include "tank_venting.hpp"
#include <stdexcept>

namespace moonflight {
namespace {
constexpr auto deuterium="liquid-deuterium";
constexpr auto helium3="liquid-helium3";

// A self-contained test ship. Use normal blueprint normalization, controller,
// battery and tick scheduling, without changing any player-owned resources.
Json test_ship(Catalog& catalog,const std::string& engine,double d,double he){
    auto thruster=catalog.default_part(engine,"p-main");
    const double nose=number(catalog.definition(thruster),"width")*.5;
    auto first=catalog.default_part("tank-sphere-small","p-D",nose+5);
    auto second=catalog.default_part("tank-sphere-small","p-He3",nose+15);
    first["fuelId"]=deuterium;first["fuelKg"]=d;
    second["fuelId"]=helium3;second["fuelKg"]=he;
    auto cabin=catalog.default_part("crew-cabin-long","p-crew",nose+23);
    auto battery=catalog.default_part("battery-5kwh","p-power",nose+26+1.845*.5);
    return {{"name","Fusion test"},{"rootId","p-crew"},
        {"parts",Json::array({thruster,first,second,cabin,battery})}};
}
const Json& by_id(const Ship& ship,const std::string& id){
    for(const auto& part:ship.parts)if(text(part,"id")==id)return part;
    throw std::runtime_error("Fusion test missing part "+id);
}
Json& engine_part(Ship& ship){
    for(auto& part:ship.parts)if(text(part,"id")=="p-main")return part;
    throw std::runtime_error("Fusion test missing engine");
}

int vent_direction_checks(Catalog& catalog){
    int count=0;
    auto check=[&](bool ok,const char* label){
        if(!ok)throw std::runtime_error(std::string("Tank vent direction: ")+label);
        ++count;
    };
    auto open=[&](Json& tank,Vec2d point){
        // Both apertures use the same coarse face label. Only their physical
        // local coordinates distinguish the two outward normals.
        record_surface_impact(catalog,tank,{{"face","back"},{"sectionOpened",true},{"diameterM",.04},
            {"atM",point.y},{"positionLocalM",{{"x",point.x},{"y",point.y}}}},1.,0.);
    };
    auto aligned=[](const Json& jet,Vec2d expected){
        const auto& normal=jet.at("normal");
        return (Vec2d{number(normal,"x"),number(normal,"y")}-expected).length()<1.e-10;
    };
    const Vec2d first{-21.,28.},second{-28.,-21.};
    for(bool mirror:{false,true}){
        auto tank=catalog.default_part("tank-sphere-large","p-radial");
        tank["mirrored"]=mirror;
        tank["angle"]=.37;
        open(tank,first);
        const auto flow=advance_tank_venting(catalog,tank,catalog.definition(tank),.04);
        const auto& jets=tank.at("cppTankFluid").at("lastJets");
        const Vec2d at{first.x,mirror?-first.y:first.y};
        const auto outward=at/at.length();
        check(jets.size()==1&&number(jets[0],"x")==at.x&&number(jets[0],"y")==at.y&&
              aligned(jets[0],outward),"70 m sphere uses mirrored part coordinates exactly once");
        check(flow.lost_kg>0.&&flow.impulse_ns>0.&&(flow.impulse_local_ns/flow.impulse_ns+outward).length()<1.e-10,
              "single outlet reaction opposes the jet");
        check(std::abs(flow.local_torque_ns)<1.e-10*flow.impulse_ns*at.length(),"no torque about tank centre");
        if(mirror)continue;
        open(tank,second);
        advance_tank_venting(catalog,tank,catalog.definition(tank),.04);
        check(jets.size()==2&&aligned(jets[0],outward)&&aligned(jets[1],second/second.length()),
              "separate directions for two holes on the same face");
        auto loaded=Json::parse(tank.dump());
        auto& cached=loaded.at("cppTankFluid").at("lastJets");
        for(auto& jet:cached)jet["normal"]={{"x",-1.},{"y",0.}};
        advance_tank_venting(catalog,loaded,catalog.definition(loaded),.04);
        check(cached.size()==2&&aligned(cached[0],outward)&&aligned(cached[1],second/second.length()),
              "reused jet records refresh stale face normals after reload");
    }
    // Both the hydraulic aperture and the impulse must follow a through
    // tear. A local pinhole and an unrelated old mark stay local.
    {
        auto tank=catalog.default_part("tank-sphere-large","p-tear-flow");
        const auto def=catalog.definition(tank);
        for(double x:{-6.,6.}){
            open(tank,{x,20.});
            tank["cppSectionDamage"].push_back({{"section","tank"},{"openingKind","open"},{"penetrated",true},
                {"openingRadiusM",10.},{"x",x},{"y",20.},{"rx",35.},{"ry",35.}});
        }
        const auto before=number(tank,"fuelKg");
        const auto flow=advance_tank_venting(catalog,tank,def,.01);
        const auto& fluid=tank.at("cppTankFluid");
        const auto& jets=fluid.at("lastJets");
        check(number(fluid,"holeAreaM2")>90.*PI&&number(fluid,"holeAreaM2")<180.*PI,
              "overlapping pressure tears cover their union once");
        check(jets.size()==2&&std::abs(number(jets[0],"areaM2")-number(jets[1],"areaM2"))<1.e-9&&
              std::abs(flow.impulse_local_ns.x)<1.e-7&&flow.impulse_local_ns.y<0.,"symmetric tears have symmetric recoil");
        check(flow.lost_kg>0.&&std::abs(before-number(tank,"fuelKg")-flow.lost_kg)<1.e-5,"torn shell finite mass balance");
        const double shared=number(jets[0],"areaM2");
        open(tank,{0.,-30.});
        const auto extra=advance_tank_venting(catalog,tank,def,.01);
        check(jets.size()==3&&std::abs(number(jets[0],"areaM2")-shared)<1.e-9&&
              std::abs(number(jets[1],"areaM2")-shared)<1.e-9&&std::abs(extra.impulse_local_ns.x)<1.e-7,
              "separate pinhole leaves shared aperture and transverse impulse unchanged");
    }
    // Standard 4 x 2.5 m capsule. The end ellipse has its centre 1.31 m
    // from the origin and semi-axes .60 and 1.25 m after the neck inset.
    const Vec2d cap{-1.79,.75};
    for(bool mirror:{false,true}){
        auto tank=catalog.default_part("tank-medium","p-end");
        tank["mirrored"]=mirror;
        tank["angle"]=.37;
        open(tank,cap);
        const auto flow=advance_tank_venting(catalog,tank,catalog.definition(tank),.04);
        const auto& jets=tank.at("cppTankFluid").at("lastJets");
        const Vec2d at{cap.x,mirror?-cap.y:cap.y};
        const Vec2d gradient{-.8/.60,(mirror?-.6:.6)/1.25};
        const auto outward=gradient/gradient.length();
        check(jets.size()==1&&number(jets[0],"x")==at.x&&number(jets[0],"y")==at.y&&
              aligned(jets[0],outward),"capsule end follows its ellipse and mirrors exactly once");
        const auto impulse=flow.impulse_local_ns;
        check(flow.impulse_ns>0.&&(impulse/flow.impulse_ns+outward).length()<1.e-10&&
              std::abs(flow.local_torque_ns-(at.x*impulse.y-at.y*impulse.x))<1.e-10*flow.impulse_ns,
              "capsule recoil and moment use the same local outlet as the jet");
        auto loaded=Json::parse(tank.dump());
        loaded.erase("cppImpactSites");
        auto& cached=loaded.at("cppTankFluid").at("lastJets").at(0);
        cached["normal"]={{"x",-1.},{"y",0.}};
        const double fuel=number(loaded,"fuelKg");
        initialize_tank_fluid(catalog,loaded,catalog.definition(loaded));
        check(aligned(cached,outward)&&number(loaded,"fuelKg")==fuel,
              "paused save refreshes stale end directions even after the drawing history rotated");
    }
    auto capsule=catalog.default_part("tank-medium","p-ordinary");
    // Legacy scars stored the box face inset and no contact normal.
    capsule["cppImpactSites"]=Json::array({
        {{"face","front"},{"x",1.88},{"y",.75},{"radiusM",.02},{"penetrated",true}},
        {{"face","top"},{"x",1.478},{"y",1.175},{"radiusM",.02},{"penetrated",true}},
        {{"face","bottom"},{"x",-.6},{"y",-1.175},{"radiusM",.02},{"penetrated",true}}
    });
    const auto flow=advance_tank_venting(catalog,capsule,catalog.definition(capsule),.04);
    const auto& jets=capsule.at("cppTankFluid").at("lastJets");
    const Vec2d end_slope{.8/.60,.6/1.25},shoulder_slope{.28/.60,.96/1.25};
    check(jets.size()==3&&aligned(jets[0],end_slope/end_slope.length())&&
          aligned(jets[1],shoulder_slope/shoulder_slope.length())&&
          std::abs(number(jets[0],"x")-1.79)<1.e-10&&std::abs(number(jets[1],"y")-1.2)<1.e-10,
          "old cap openings reconstruct either face from the saved tangent coordinate");
    check(aligned(jets[2],{0.,-1.})&&number(jets[2],"y")==-1.25,
          "straight barrel keeps a perpendicular outlet at an offset point");
    const auto sum=end_slope/end_slope.length()+shoulder_slope/shoulder_slope.length()+Vec2d{0.,-1.};
    check(flow.impulse_ns>0.&&(flow.impulse_local_ns/flow.impulse_ns+sum/sum.length()).length()<1.e-10,
          "three equal openings produce the opposite resultant impulse");
    validate_damage_visual_state(capsule);
    return count;
}

int capsule_melt_checks(Catalog& catalog){
    int count=0;
    for(const std::string id:{"tank-small","tank-medium","tank-large"}){
        auto check=[&](bool ok,const char* label){
            if(!ok)throw std::runtime_error(id+" thermal damage: "+label);
            ++count;
        };
        auto tank=catalog.default_part(id,"p-melt");
        tank["mirrored"]=id=="tank-medium";
        const auto def=catalog.definition(tank);
        const double fuel=number(tank,"fuelKg"),half=number(def,"height")*.5;
        const Vec2d at{0.,half},normal{0.,1.};
        auto heat=[&](double fraction,double time){
            apply_capsule_heat(catalog,tank,at,normal,fraction,.02,time);
            validate_damage_visual_state(tank);
        };
        heat(.01,1.);
        const auto spot=tank.at("cppImpactSites").front();
        check(flag(spot,"tankMelt")&&!flag(spot,"penetrated")&&!tank_has_opening(tank)&&
              number(spot,"y")==half&&number(spot,"meltWear")==.01,"local hot spot without a leak");
        heat(.06,2.);
        const auto opened=tank.at("cppImpactSites").front();
        const auto initial=tank.at("cppTankFluid").at("holes").front();
        check(flag(opened,"penetrated")&&number(opened,"radiusM")>0.&&tank_has_opening(tank)&&
              number(opened,"fluidHoleId")==number(initial,"id"),"hot spot opens a physical outlet");

        // Continue heating the original opening across a JSON save boundary.
        tank=Json::parse(tank.dump());
        validate_damage_visual_state(tank);
        validate_tank_fluid_state(tank);
        heat(.05,3.);
        const auto& marks=tank.at("cppImpactSites");
        const auto& fluid=tank.at("cppTankFluid");
        const auto& holes=fluid.at("holes");
        const double radius=number(marks.front(),"radiusM");
        check(marks.size()==1&&holes.size()==1&&number(holes.front(),"id")==number(initial,"id")&&
              radius>number(opened,"radiusM")&&number(marks.front(),"openedAtS")==2.,
              "one enlarged outlet after reload");
        check(std::abs(number(holes.front(),"areaM2")-PI*radius*radius)<1.e-12&&
              number(tank,"fuelKg")==fuel,"growth replaces area without consuming fuel");
        const auto flow=advance_tank_venting(catalog,tank,def,.04);
        check(flow.lost_kg>0.&&std::abs(fuel-number(tank,"fuelKg")-flow.lost_kg)<1.e-8&&
              fluid.at("lastJets").size()==1&&number(tank,"leakKgS")>0.,"exactly one fuel debit");

        for(int i=0;i<4;++i)heat(.05,4.+i);
        const double health=number(tank,"health"),area=number(holes.front(),"areaM2");
        heat(.05,8.);
        check(number(marks.front(),"meltWear")==.30&&marks.size()==1&&holes.size()==1&&
              number(holes.front(),"areaM2")==area&&number(tank,"health")==health&&
              health>0.&&!flag(tank,"destroyed")&&flag(tank,"attached",true),
              "saturated opening preserves the remaining structure");

        // An independent opening on the rounded end retains its oblique normal.
        const double cap=std::min(.56*half,.45*number(def,"width"));
        const Vec2d end{number(def,"width")*.5-.2*cap,-.6*half},slope{.8/cap,-.6/half};
        const auto outward=slope/slope.length();
        apply_capsule_heat(catalog,tank,end,outward,.07,.02,9.);
        check(marks.size()==2&&holes.size()==2&&number(holes.front(),"areaM2")==area&&
              number(holes.back(),"id")!=number(initial,"id"),"second outlet independent of first");
        advance_tank_venting(catalog,tank,def,.04);
        const auto& jets=fluid.at("lastJets");
        const auto& n=jets.at(1).at("normal");
        check(jets.size()==2&&(Vec2d{number(n,"x"),number(n,"y")}-outward).length()<1.e-10,
              "rounded end jet follows the stored outward normal");
        validate_tank_fluid_state(tank);
        validate_damage_visual_state(tank);
        auto invalid=tank;
        invalid["cppImpactSites"][0]["meltWear"]=-.01;
        bool rejected=false;
        try{validate_damage_visual_state(invalid);}catch(const std::invalid_argument&){rejected=true;}
        check(rejected,"reject invalid saved wear");

        tank["laserSurfaceSite"]={{"valid",true},{"x",at.x},{"y",at.y}};
        tank["laserSurfaceEnergyJ"]=12.;
        tank["laserSurfaceExposureS"]=1.;
        const auto clean=pristine_design_blueprint(catalog,{{"name","QA"},{"rootId","p-melt"},{"parts",Json::array({tank})}}).at("parts").at(0);
        check(!clean.contains("cppImpactSites")&&!clean.contains("cppTankFluid")&&
              !clean.contains("laserSurfaceSite")&&!clean.contains("laserSurfaceEnergyJ")&&
              !clean.contains("laserSurfaceExposureS")&&!tank_has_opening(clean),"clean blueprint omits live heat and holes");
        auto dry=catalog.default_part(id,"p-dry");
        dry["fuelKg"]=0.;
        apply_capsule_heat(catalog,dry,at,normal,.07,.02,1.);
        const auto empty=advance_tank_venting(catalog,dry,def,.04);
        check(flag(dry.at("cppImpactSites").front(),"penetrated")&&empty.lost_kg==0.&&
              empty.impulse_ns==0.&&number(dry,"leakKgS")==0.&&dry.at("cppTankFluid").at("lastJets").empty(),
              "empty tank retains the opening without a jet");
    }
    return count;
}
}

Json fusion_propulsion_self_test(Catalog& catalog){
    Json results=Json::array();
    int checks=0;
    for(const std::string engine:{"engine-daedalus-bronto","engine-daedalus-titan","engine-z-pinch"}){
        auto check=[&](bool passed,const std::string& test){
            if(!passed)throw std::runtime_error(engine+" failed "+test);
            ++checks;
        };
        auto near=[&](double actual,double expected,const std::string& test){
            check(std::isfinite(actual)&&std::abs(actual-expected)<=1.e-9*std::max(1.,std::abs(expected)),test);
        };
        Simulation sim(&catalog);
        sim.settings["realtimeBudget"]=false;
        auto reset=[&](double d,double he){
            sim.reset(test_ship(catalog,engine,d,he),false);
            check(sim.ships.size()==1&&sim.player()&&sim.controllable(*sim.player()),"powered connected test ship");
            sim.engine_latched=true;
        };
        reset(4.,9.);
        const auto& spec=catalog.parts.at(engine);
        const auto& modules=fusion_module_cells(spec);
        check(!modules.empty()&&modules.size()<=256,"bounded module layout");
        {
            Json piece=catalog.default_part(engine,"p-drive");
            const auto& face=modules.front().front();
            Vec2d local{};
            for(auto q:face)local=local+q;
            local=local/double(face.size());
            const auto original=fusion_structure_mass(piece,spec);
            check(!wear_fusion_module(piece,spec,local,.01,.25,false),"light hit retains module");
            check(fusion_module_islands(piece,spec).size()==1,"all intact modules connected");
            near(fusion_structure_mass(piece,spec).mass,original.mass,"intact mass after surface damage");
            check(piece.contains("cppFusionWear")&&!piece.contains("cppFusionSplitPending"),"wear does not partition");
            piece=Json::parse(piece.dump());
            validate_fusion_structure(piece,spec);
            check(wear_fusion_module(piece,spec,local,.01,32.,false),"cumulative module loss");
            const auto mask=text(piece,"cppFusionModules");
            check(std::count(mask.begin(),mask.end(),'0')==1&&!piece.contains("cppFusionRings"),"local mask, no cut history");
            const Json ejected={{"cppFusionModules",piece.at("cppFusionEjecta")}};
            near(fusion_structure_mass(piece,spec).mass+fusion_structure_mass(ejected,spec).mass,original.mass,
                 "module mass balance");
            validate_fusion_structure(piece,spec);
            auto malformed=piece;
            malformed["cppFusionModules"]=mask+"1";
            bool rejected=false;
            try{validate_fusion_structure(malformed,spec);}catch(const std::invalid_argument&){rejected=true;}
            check(rejected,"invalid saved module mask");
            auto hot=catalog.default_part(engine,"p-hot");
            check(wear_fusion_module(hot,spec,local,.01,32.,true)&&!hot.contains("cppFusionEjecta"),"thermal failure has no mechanical chips");
            auto clean=pristine_design_blueprint(catalog,{{"name","QA"},{"rootId","p-hot"},{"parts",Json::array({hot})}});
            check(!clean.at("parts").front().contains("cppFusionModules"),"fresh blueprint has no runtime mask");
        }
        if(engine=="engine-z-pinch"){
            const auto& mounted=catalog.definition(by_id(*sim.player(),"p-main"));
            near(number(mounted,"width"),150.,"Z-pinch length");
            near(number(mounted,"height"),19.25,"Z-pinch proportional span");
            near(fusion_outlet_radius(mounted),19.25*43./91.,"scaled magnetic nozzle");
            double front=0.,back=0.,radius=0.;
            for(const auto& ring:fusion_engine_geometry(mounted))for(const auto& p:ring){
                front=std::max(front,p.x);back=std::min(back,p.x);
                radius=std::max(radius,std::abs(p.y));
            }
            near(front,75.,"Z-pinch mount plane");
            near(back,-75.,"Z-pinch outlet plane");
            near(radius,19.25*.5,"Z-pinch collision span");
        }
        const double thrust=number(spec,"thrustN"),isp=number(spec,"ispSeconds");
        const double rate=thrust/(G0*isp),mass=number(sim.player()->stats,"massKg");
        const auto drive=sim.drive(*sim.player());
        check(thrust>0&&isp>0&&drive.at("flows").size()==2,"two physical propellants");
        near(number(drive,"netThrustN"),thrust,"thrust");
        near(number(drive,"ispSeconds"),isp,"specific impulse");
        near(number(drive.at("flows"),deuterium),.4*rate,"D rate");
        near(number(drive.at("flows"),helium3),.6*rate,"He3 rate");
        // Only 10 kg can react, with the extra 3 kg of He3 left on board.
        const double dv=sim.remaining_dv(*sim.player());
        near(dv,G0*isp*std::log1p(10./(mass-10.)),"limited delta-v");
        sim.throttle=.5;
        sim.advance(.04);
        near(number(sim.player()->runtime,"lastThrustN"),.5*thrust,"actual half thrust");
        near(number(by_id(*sim.player(),"p-D"),"fuelKg"),4.-.4*rate*.02,"D used");
        near(number(by_id(*sim.player(),"p-He3"),"fuelKg"),9.-.6*rate*.02,"He3 used");
        const auto& motor=by_id(*sim.player(),"p-main");
        near(number(motor,"lastPropulsionHeatW"),.5*number(spec,"propulsionHeatW"),"structural heat");
        check(!flag(motor,"engineThermalFailed")&&!flag(motor,"engineThermalTrip"),"thermal protection at startup");
        for(bool d_first:{true,false}){
            reset(d_first?0.:1.,d_first?1.:0.);
            check(sim.drive(*sim.player()).at("jets").empty()&&sim.remaining_dv(*sim.player())==0.,"one empty tank");
            sim.advance(.04);
            near(number(sim.player()->runtime,"lastThrustN"),0.,"no thrust with missing supply");
            near(number(by_id(*sim.player(),d_first?"p-He3":"p-D"),"fuelKg"),1.,"unpaired propellant preserved");
            // The limiting component lasts exactly 0.01 s of a 0.04 s step.
            reset(d_first?.4*rate*.01:1.,d_first?1.:.6*rate*.01);
            sim.advance(.04);
            near(number(by_id(*sim.player(),d_first?"p-D":"p-He3"),"fuelKg"),0.,"limiting tank emptied");
            near(number(by_id(*sim.player(),d_first?"p-He3":"p-D"),"fuelKg"),1.-(d_first?.6:.4)*rate*.01,"stop at limiting tank");
            check(sim.drive(*sim.player()).at("jets").empty()&&sim.remaining_dv(*sim.player())==0.,"no residual impulse");
        }
        const int intact_checks=checks;
        reset(4.,9.);
        auto& nozzle=engine_part(*sim.player());
        const Vec2d exit={-.47*number(spec,"width"),0.};
        damage_propulsion_section(catalog,nozzle,exit,.04,false,.2,0.);
        check(text(nozzle.at("cppSectionDamage").front(),"section")=="nozzle","exhaust section");
        const auto reduced=sim.drive(*sim.player());
        near(number(reduced,"netThrustN"),.75*thrust,"local nozzle derating");
        near(number(reduced,"flowKgS"),.75*rate,"derated propellant use");
        near(number(reduced.at("jets").front(),"propulsionHeatW"),.75*number(spec,"propulsionHeatW"),"derated heat");
        damage_propulsion_section(catalog,nozzle,exit,.2,true,.2,.01);
        check(nozzle.at("cppSectionDamage").size()==1&&sim.drive(*sim.player()).at("jets").empty(),
              "repeat nozzle damage isolates engine");
        if(engine=="engine-z-pinch"){
            reset(4.,9.);
            auto& coil=engine_part(*sim.player());
            damage_propulsion_section(catalog,coil,{150.*(.5-(181.-24.)/708.),0.},.06,true,.2,0.);
            check(text(coil.at("cppSectionDamage").front(),"section")=="coil","pinch collar classification");
            near(number(sim.drive(*sim.player()),"netThrustN"),.75*thrust,"one coil out");
            sim.engine_latched=false;
            sim.advance(.04);
            near(number(by_id(*sim.player(),"p-D"),"fuelKg"),4.,"coil has no artificial fuel loss");
        }else{
            const double cx=engine=="engine-daedalus-titan"?21.:60.*(.5-143./479.);
            reset(4.,9.);
            sim.engine_latched=false;
            auto& pump=engine_part(*sim.player());
            check(!damage_propulsion_section(catalog,pump,{cx,0.},.025,false,.12,0.),"partial shell flake");
            check(damage_propulsion_section(catalog,pump,{cx+.05,0.},.025,false,.12,0.),"shell breach by accumulation");
            const auto& holes=pump.at("cppSectionDamage");
            check(!holes.front().contains("frameCuts"),"opening hit leaves the support intact");
            damage_propulsion_section(catalog,pump,{cx,0.},.002,true,.12,.01);
            check(holes.size()==1&&holes.front().at("frameCuts").size()==1,"repeat exposed feed frame");
            validate_damage_visual_state(pump);
            check(holes.size()==1&&text(holes.front(),"section")=="vessel"&&number(holes.front(),"index")==1,
                  "central feed buffer");
            const double radius=number(holes.front(),"ry");
            damage_propulsion_section(catalog,pump,{cx,.4*radius},.01,true,.12,.01);
            damage_propulsion_section(catalog,pump,{cx,-2.*radius},.08,true,.12,.01);
            check(holes.size()==3&&number(holes.back(),"index")==0,"two holes and second independent branch");
            check(!holes[1].contains("frameCuts")&&!holes[2].contains("frameCuts"),"isolated openings and neighbouring vessels");
            sim.advance(.04);
            const auto& leaking=engine_part(*sim.player()).at("cppSectionDamage");
            double loss=0.;
            for(const auto& mark:leaking){
                check(number(mark,"leakKgS")>0.&&number(mark,"lostKg")>0.,"vent while unpowered");
                loss+=number(mark,"lostKg");
            }
            check(leaking[0].contains("bufferKg")&&!leaking[1].contains("bufferKg")&&leaking[2].contains("bufferKg"),
                  "one stock allocation per vessel");
            near(number(by_id(*sim.player(),"p-D"),"fuelKg"),4.-.4*loss,"vented deuterium debit");
            near(number(by_id(*sim.player(),"p-He3"),"fuelKg"),9.-.6*loss,"vented helium debit");
            near(number(sim.player()->runtime,"lastFuelLossKg"),loss,"no duplicated leak");
            Simulation loaded(&catalog);
            loaded.restore(Json::parse(sim.save().dump()));
            check(loaded.player()&&engine_part(*loaded.player()).at("cppSectionDamage")==leaking,
                  "preserve buffer quotas and elapsed vent time on reload");
            loaded.engine_latched=true;
            loaded.throttle=.5;
            const double powered_rate=number(loaded.drive(*loaded.player(),.5),"flowKgS");
            check(powered_rate>0.&&powered_rate<.5*rate,"intact branch still powers damaged engine");
            loaded.advance(.04);
            const double total_loss=number(loaded.player()->runtime,"lastFuelLossKg");
            check(total_loss>loss,"resumed burn and simultaneous leak");
            near(number(by_id(*loaded.player(),"p-D"),"fuelKg"),4.-.4*(total_loss+.04*powered_rate),
                 "burn and leak share deuterium");
            near(number(by_id(*loaded.player(),"p-He3"),"fuelKg"),9.-.6*(total_loss+.04*powered_rate),
                 "burn and leak share helium");
            const double extra=advance_propulsion_leaks(catalog,*sim.player(),31.,false);
            check(extra>0.&&extra+loss<=.5+1.e-10,"bounded buffer inventory");
            near(advance_propulsion_leaks(catalog,*sim.player(),1.,false),0.,"automatic isolation");
            check(!propulsion_leak_pending(engine_part(*sim.player())),"isolated branches stop updating");
            reset(0.,9.);
            sim.engine_latched=false;
            damage_propulsion_section(catalog,engine_part(*sim.player()),{cx,0.},.08,true,.2,0.);
            sim.advance(.04);
            near(number(engine_part(*sim.player()).at("cppSectionDamage").front(),"leakKgS"),0.,"no imaginary leak");
            near(number(by_id(*sim.player(),"p-He3"),"fuelKg"),9.,"unpaired external stock untouched");
        }
        if(engine=="engine-z-pinch"){
            for(bool thermal:{false,true}){
                double reference=0.;
                for(auto id:{"tank-sphere-small","tank-sphere-large"}){
                    auto sample=catalog.default_part(id,"p-size");
                    damage_propulsion_section(catalog,sample,{},thermal?.08:.01,true,.02,7.,thermal?"laser":"impact");
                    const auto& hole=sample.at("cppSectionDamage").front();
                    const double radius=number(hole,"openingRadiusM");
                    if(thermal){
                        check(text(hole,"openingKind")=="melt"&&number(hole,"lastMeltS")==7.,
                              "melt time tied to localized shell damage");
                    }else check(text(hole,"openingKind")=="pierce","localized puncture");
                    check(radius>=.02&&radius<=.022,"localized aperture stays near contact footprint");
                    if(reference)near(radius,reference,"local opening does not scale with tank size");
                    reference=radius;
                }
            }
            auto tank=catalog.default_part("tank-sphere-large","p-frame-test");
            const double r=number(catalog.definition(tank),"width")*.5;
            const Vec2d outer{r*.997,0.};
            auto strike=[&](Vec2d pos){
                damage_propulsion_section(catalog,tank,pos,.13,true,.05,2.);
                validate_damage_visual_state(tank);
            };
            strike(outer);
            const auto& marks=tank.at("cppSectionDamage");
            check(!marks.front().contains("frameCuts"),"first tank contact exposes intact ribs");
            const auto opening=pressure_opening(marks.front());
            const auto center=opening.at(0.,0.);
            check(!opening.covers(outer)&&opening.covers(center),"rim moved inboard");
            strike(outer);
            const auto& cuts=marks.front().at("frameCuts");
            check(cuts.size()==1&&opening.covers({number(cuts.front(),"x"),number(cuts.front(),"y")}),
                  "rim recontact registered inside original aperture");
            const double width=number(cuts.front(),"radiusM");
            strike(center);
            check(marks.size()==1&&cuts.size()==1&&number(cuts.front(),"radiusM")>=width,"visible frame resists duplicate marks");
            auto invalid=tank;
            invalid["cppSectionDamage"][0]["frameCuts"][0]["radiusM"]=-1.;
            bool rejected=false;
            try{validate_damage_visual_state(invalid);}catch(const std::invalid_argument&){rejected=true;}
            check(rejected,"invalid internal cut rejected");
            const auto cutCopy=cuts;
            strike({-.6*r,.2*r});
            check(marks.size()==2&&marks.front().at("frameCuts")==cutCopy&&!marks.back().contains("frameCuts"),
                  "a first opening elsewhere does not damage the old frame");
        }
        results.push_back({{"id",engine},{"modules",modules.size()},{"thrustN",thrust},{"flowKgS",rate},{"deltaVMS",dv},{"sectionChecks",checks-intact_checks}});
    }
    const int vent_checks=vent_direction_checks(catalog);
    const int melt_checks=capsule_melt_checks(catalog);
    return {{"passed",true},{"checks",checks+vent_checks+melt_checks},{"ventDirectionChecks",vent_checks},
            {"capsuleMeltChecks",melt_checks},{"engines",results}};
}
}
