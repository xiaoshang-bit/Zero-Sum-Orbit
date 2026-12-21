#include "structures_fixtures.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include "core/truss_geometry.hpp"
#include "core/assembly_part.hpp"
#include "core/assembly_placement.hpp"
#include "core/damage_effects.hpp"
#include "core/fusion_geometry.hpp"
#include "core/pressure_opening.hpp"
#include "core/systems.hpp"
#include "lunar_ui.hpp"
#include <iterator>
using namespace moonflight;
namespace godot {
namespace {
bool damage_armor(MoonFlightApp& app,const std::string& command,bool hot){
    auto& catalog=*app.catalog;
    auto frame=catalog.default_part("armor-frame","p-armor-detail");
    frame["frameNodes"]=default_armor_frame_nodes(3.25,2.84);
    frame["armor"]=Json::array({{{"id","a-skin"},{"materialId","MAT-015"},{"thicknessMm",15.},{"gapMm",0.}}});
    app.editor->set_blueprint({{"name","独立装甲 · 局部破损"},{"rootId","p-armor-detail"},{"parts",Json::array({frame})}});
    app.editor->selection=Json::array();
    auto& sim=*app.sim;
    sim.reset(app.editor->blueprint,false);
    if(!sim.player()||sim.ships.size()!=1||sim.player()->parts.size()!=1)
        throw std::runtime_error("Expected a single armor frame");
    auto& ship=*sim.player();
    auto& part=ship.parts.front();
    const auto definition=catalog.definition(part);
    const double width=number(definition,"width"),height=number(definition,"height");
    ship.state=circular_state("earth",400.,-1.39);
    ship.state.theta=ship.state.omega=ship.hold_angle=0.;
    sim.engine_latched=false;sim.throttle=0.;sim.paused=true;
    // Keep precisely the same local marks, material and orientation at both ages.
    struct Mark{Vec2d position;double radius;};
    const Mark marks[]={{{-1.54,.74},.136},{{-1.19,-.42},.045},{{-.92,.90},.068},
                        {{-.61,.24},.116},{{-.37,-.96},.093},{{.02,-.06},.182},
                        {{.43,.14},.048},{{.62,1.34},.158},{{.79,-.58},.063},
                        {{1.25,-1.18},.138},{{1.37,.42},.084}};
    const double work=std::max(1.,number(definition,"hp",100))*20.;
    for(const auto& mark:marks){
        const auto q=mark.position;
        const Json hit={{"kind","impact"},{"positionLocalM",{{"x",q.x},{"y",q.y}}},
                        {"face",q.y<0.?"bottom":"top"},{"atM",q.x},{"diameterM",mark.radius*2.},{"timeS",sim.time}};
        armor_frame_damage(part,q,mark.radius,1.);
        record_surface_impact(catalog,part,hit,work,work);
    }
    validate_damage_visual_state(part);
    const auto& sites=part.at("cppImpactSites");
    const auto& wounds=part.at("frameDamage");
    if(sites.size()!=std::size(marks)||wounds.empty()||flag(part,"destroyed")||!flag(part,"attached",true))
        throw std::runtime_error("Expected eleven distinct marks on an intact armor frame");
    // Sample the flight clock directly so orbital motion cannot shift the comparison.
    const double elapsed=hot?.11:10.;
    sim.time=ship.state.t=elapsed;
    sim.refresh_ship_stats(ship);
    const auto& com=ship.stats.at("com");
    const auto viewport=app.get_size();
    const double scale=std::min({610./width,.93*viewport.x/width,.93*viewport.y/height});
    app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();
    app.set_meta("cinematic_clear_screen",true);
    app.preferences["showEffects"]=true;
    app.preferences["showParticles"]=true;
    app.ship_scale=scale;
    app.camera={number(part,"x")-number(com,"x"),number(part,"y")-number(com,"y")};
    Json report={{"case",command},{"typeId",text(part,"typeId")},{"materialId",text(part.at("armor").front(),"materialId")},
                 {"timeS",sim.time},{"impactAgeS",elapsed},{"temperatureK",number(part,"temperatureK")},
                 {"pixelsPerM",scale},{"widthPx",width*scale},{"heightPx",height*scale},
                 {"impactSites",sites},{"frameDamage",wounds},{"hits",sites.size()}};
    for(size_t i=0;i<sites.size();++i){
        const auto& site=sites[i];
        const double x=number(site,"x"),y=number(site,"y");
        if(!flag(site,"frameLocal")||!flag(site,"penetrated")||number(site,"temperatureK")<=0.||
           std::abs(sim.time-number(site,"timeS")-elapsed)>1.e-8||
           std::hypot(x-marks[i].position.x,y-marks[i].position.y)>1.e-8||
           std::abs(number(site,"radiusM")-marks[i].radius)>1.e-8)
            throw std::runtime_error("Unexpected armor mark position, time or temperature");
        report["screenSitesPx"].push_back({{"x",viewport.x*.5+x*scale},{"y",viewport.y*.5-y*scale},
                                           {"radius",number(site,"radiusM")*scale}});
    }
    app.rebuild();
    app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
    return true;
}
bool damage_internal(MoonFlightApp& app,const std::string& command){
    const auto tank=app.catalog->default_part("tank-sphere-large","p-internal");
    app.editor->set_blueprint({{"name","大型球罐 · 内部框架"},{"rootId","p-internal"},{"parts",Json::array({tank})}});
    app.editor->selection=Json::array();
    auto& sim=*app.sim;
    sim.reset(app.editor->blueprint,false);
    if(!sim.player()||sim.ships.size()!=1||sim.player()->parts.size()!=1)
        throw std::runtime_error("Expected a single cutaway vessel");
    auto& ship=*sim.player();
    ship.state=circular_state("earth",400.,-1.39);
    ship.state.theta=ship.state.omega=ship.hold_angle=0.;
    sim.engine_latched=false;sim.throttle=0.;sim.paused=true;
    const auto& part=ship.parts.front();
    const auto& com=ship.stats.at("com");
    const double width=number(app.catalog->definition(part),"width");
    const auto viewport=app.get_size();
    const double diameter=std::min(780.,.94*std::min(viewport.x,viewport.y));
    app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();
    app.set_meta("cinematic_clear_screen",true);
    app.set_meta("fixture_vessel_frame",true);
    app.preferences["showEffects"]=false;
    app.ship_scale=diameter/width;
    app.camera={number(part,"x")-number(com,"x"),number(part,"y")-number(com,"y")};
    const Json report={{"case",command},{"typeId",text(part,"typeId")},{"ships",sim.ships.size()},
                       {"partCount",ship.parts.size()},{"cutaway",true},{"diameterPx",diameter},
                       {"pixelsPerM",app.ship_scale},{"centerPx",{{"x",viewport.x*.5},{"y",viewport.y*.5}}}};
    app.rebuild();
    app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
    return true;
}
bool damage_types(MoonFlightApp& app,const std::string& command){
    auto& catalog=*app.catalog;
    const std::string type="tank-sphere-large";
    const auto definition=catalog.definition(catalog.default_part(type,"p-sample"));
    const double width=number(definition,"width"),radius=.5*width;
    struct Sample{const char* id;const char* kind;double fraction;bool through;const char* opening;};
    const Sample samples[]={{"p-left","collision",.085,false,"open"},{"p-middle","impact",.018,true,"pierce"},
                            {"p-right","laser",.08,false,"melt"},{"p-micro","impact",.005,true,"pierce"}};
    Json parts=Json::array();
    for(const auto& s:samples){
        auto p=catalog.default_part(type,s.id,(double(parts.size())-1.5)*width,0.);
        p["fuelKg"]=.8*number(definition,"capacityKg");
        parts.push_back(p);
    }
    app.editor->set_blueprint({{"name","球罐 · 局部损伤对照"},{"rootId","p-middle"},{"parts",parts}});
    app.editor->selection=Json::array();
    auto& sim=*app.sim;
    sim.reset(app.editor->blueprint,false);
    if(!sim.player()||sim.ships.size()!=1||sim.player()->parts.size()!=parts.size())
        throw std::runtime_error("Disconnected tank comparison");
    auto& ship=*sim.player();
    ship.state=circular_state("earth",400.,-1.39);
    ship.state.theta=ship.state.omega=ship.hold_angle=0.;
    sim.engine_latched=false;
    sim.throttle=0.;
    sim.paused=true;
    Json report={{"case",command},{"typeId",type},{"ships",sim.ships.size()},{"partCount",parts.size()}};
    const auto viewport=app.get_size();
    const bool full_tank=command=="fixture:heavy-layer-damage-thermal-far";
    const bool thermal_hot=full_tank||command=="fixture:heavy-layer-damage-thermal-hot";
    const bool thermal=thermal_hot||command=="fixture:heavy-layer-damage-thermal-cold";
    const bool pinhole=command=="fixture:heavy-layer-damage-small-pierce";
    const bool micro=command=="fixture:heavy-layer-damage-micro-pair";
    const double scale=full_tank?viewport.y/78.:thermal||pinhole?viewport.y/16.:micro?viewport.y/.52:
                       std::min(viewport.x*.95/4.,viewport.y*.75)/width;
    double center=0.;
    for(const auto& s:samples){
        auto part=std::find_if(ship.parts.begin(),ship.parts.end(),[&](const auto& p){return text(p,"id")==s.id;});
        if(part==ship.parts.end())throw std::runtime_error("Missing tank comparison sample");
        auto& p=*part;
        center+=number(p,"x")/4.;
        const bool small=std::string_view(s.id)=="p-micro";
        const double diameter=small?.04:1.2;
        Json data={{"id",s.id},{"kind",s.kind},{"fraction",s.fraction},{"through",s.through},{"diameterM",diameter}};
        auto mark=[&](Vec2d relative){
            const auto q=relative*radius;
            if(!assembly_part_contains(catalog,p,{number(p,"x")+q.x,number(p,"y")+q.y}))
                throw std::runtime_error("Comparison point outside tank");
            Json hit={{"kind",s.kind},{"face",q.y<0.?"bottom":"top"},{"atM",q.x},{"timeS",sim.time},
                      {"positionLocalM",{{"x",q.x},{"y",q.y}}},{"diameterM",diameter}};
            bool opened=false;
            if(!local_part_damage(catalog,p,hit,s.fraction,s.through,&opened))
                throw std::runtime_error("Missing tank damage response");
            hit["sectionOpened"]=opened;
            const double work=s.fraction*std::max(250.,number(definition,"coreDryMassKg",number(definition,"dryMassKg"))*45.);
            record_surface_impact(catalog,p,hit,work,s.through?work:0.);
            data["opened"].push_back(opened);
        };
        if(small){
            // Keep the original comparison at normal scale. Move the pair
            // closer together for a macro view of two separate pinholes.
            const double dx=micro?.002:.04;
            for(const auto& q:{Vec2d{-.6-dx,.36},Vec2d{-.6+dx,.36},Vec2d{-.12,.79},Vec2d{.55,.48},
                               Vec2d{.73,-.21},Vec2d{.18,-.66},Vec2d{-.58,-.48}})mark(q);
        }else mark({-.49,.60});
        const auto& sections=p.at("cppSectionDamage");
        const auto& sites=p.at("cppImpactSites");
        if(sections.size()!=(small?7:1)||sites.size()!=sections.size()||number(p,"health")<=0.||flag(p,"destroyed"))
            throw std::runtime_error(std::string("Unexpected damage in comparison: ")+s.id);
        for(const auto& zone:sections){
            if(text(zone,"section")!="tank"||number(zone,"damage")<=0.||!flag(zone,"penetrated")||
               text(zone,"openingKind")!=s.opening||number(zone,"openingRadiusM")<=0.)
                throw std::runtime_error(std::string("Unexpected local tank damage: ")+s.id);
        }
        if(small){
            const double spacing=std::hypot(number(sections[0],"x")-number(sections[1],"x"),
                                            number(sections[0],"y")-number(sections[1],"y"));
            if(std::abs(spacing/radius-(micro?.004:.08))>1.e-8||
               spacing<=number(sections[0],"openingRadiusM")+number(sections[1],"openingRadiusM"))
                throw std::runtime_error("Small tank openings failed to remain distinct");
            data["pairDistanceM"]=spacing;
            data["pairDistancePx"]=spacing*scale;
        }
        data["sectionDamage"]=sections;
        data["sectionCount"]=sections.size();
        data["impactSites"]=sites;
        data["health"]=number(p,"health");
        data["centerXM"]=number(p,"x");
        report["samples"].push_back(data);
    }
    sim.refresh_ship_stats(ship);
    const auto& com=ship.stats.at("com");
    app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();
    app.set_meta("cinematic_clear_screen",true);
    // Use the same material-space view at both ages. No orbit advance,
    // camera tracking, debris or vent spray can hide the lip in this fixture.
    sim.time=ship.state.t=thermal_hot?.065:8.;
    report["ageS"]=sim.time;
    if(thermal||pinhole||micro){
        const auto& target=report.at("samples").at(thermal?2:pinhole?1:3);
        const auto& zone=target.at("sectionDamage").front();
        if(thermal&&(!zone.contains("lastMeltS")||text(zone,"openingKind")!="melt"))
            throw std::runtime_error("Missing thermal rim timestamp");
        center=number(target,"centerXM")+(full_tank?0.:micro?-.60:-.49)*radius;
        report["focus"]=text(target,"id");
    }
    const double focus_y=(full_tank?0.:thermal||pinhole?.60:micro?.36:0.)*radius;
    app.preferences["showEffects"]=false;
    app.ship_scale=scale;
    app.camera={center-number(com,"x"),focus_y-number(com,"y")};
    report["pixelsPerM"]=scale;
    for(auto& data:report["samples"]){
        const double cx=.5*viewport.x+(number(data,"centerXM")-center)*scale;
        for(const auto& site:data.at("sectionDamage"))
            data["screenSitesPx"].push_back({{"x",cx+number(site,"x")*scale},{"y",.5*viewport.y+(focus_y-number(site,"y"))*scale}});
    }
    app.rebuild();
    app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
    return true;
}
bool damage_detail(MoonFlightApp& app,const std::string& command,const std::string& mode){
    const bool close=mode=="pinch-close",pinch=close||mode=="pinch-wide";
    const bool diagonal=mode=="titan-diagonal",crossing=mode=="cross",frame=mode=="beam"||crossing||diagonal;
    const bool paired_tank=mode=="tank-frame-before"||mode=="tank-frame-after";
    const bool paired_vessel=mode=="vessel-frame-before"||mode=="vessel-frame-after";
    const bool paired=paired_tank||paired_vessel;
    const bool again=mode=="vessel-frame-after"||mode=="tank-frame-after";
    const bool turned=mode=="tank-turned",oblique=mode=="tank-oblique"||turned;
    const bool opened=mode=="tank-open"||oblique,tank=mode=="tank"||opened||paired_tank;
    const bool flash=mode=="vessel-flash",overlap=mode=="vessel-overlap",upper_vessel=paired_vessel||flash||overlap||mode=="vessel-late";
    const bool vessel=mode=="titan-tank"||upper_vessel,drive=mode=="titan-drive";
    if(!frame&&!tank&&!vessel&&!drive&&!pinch)return false;
    const std::string type=pinch?"engine-z-pinch":diagonal?"structural-giant-titan":
                           frame?"structural-giant-pinch":tank?"tank-sphere-large":"engine-daedalus-titan";
    auto& catalog=*app.catalog;
    auto target=catalog.default_part(type,"p-detail");
    const auto definition=catalog.definition(target);
    const double width=number(definition,"width"),height=number(definition,"height");
    if(tank)target["fuelKg"]=.8*number(definition,"capacityKg");
    Json parts=Json::array({target});
    double edge=width*.5;
    auto attach=[&](const char* kind,const char* id){
        const double span=number(catalog.parts.at(kind),"width");
        parts.push_back(catalog.default_part(kind,id,edge+span*.5,0.));
        edge+=span;
    };
    // Keep both real feed inventories on the test vehicle. There is no
    // synthetic fuel source in a Daedalus engine's three integral vessels.
    if(vessel||drive){
        attach("tank-sphere-small","p-D");
        attach("tank-sphere-small","p-He3");
        parts.back()["fuelId"]="liquid-helium3";
        parts.back()["fuelKg"]=number(catalog.definition(parts.back()),"capacityKg");
    }
    attach("crew-cabin-long","p-control");
    attach("battery-5kwh","p-battery");
    app.editor->set_blueprint({{"name",text(definition,"name")+" · 局部损伤"},
                               {"rootId","p-control"},{"parts",parts}});
    app.editor->selection=Json::array();
    auto& sim=*app.sim;
    sim.reset(app.editor->blueprint,false);
    auto subject=[&]() -> Json& {
        auto* ship=sim.player();
        if(!ship||sim.ships.size()!=1||ship->parts.size()!=parts.size())
            throw std::runtime_error("Disconnected damage fixture: "+mode);
        for(auto& part:ship->parts)if(text(part,"id")=="p-detail")return part;
        throw std::runtime_error("Missing inspection part: "+mode);
    };
    auto fuel=[&](){
        double kg=0.;
        for(const auto& part:sim.player()->parts)kg+=number(part,"fuelKg");
        return kg;
    };
    auto& sample=subject();
    auto& ship=*sim.player();
    ship.state=circular_state("earth",400.,-1.39);
    ship.state.theta=ship.state.omega=ship.hold_angle=0.;
    sim.engine_latched=false;
    sim.throttle=0.;
    sim.settings["infiniteFuel"]=false;
    sim.settings["realtimeBudget"]=false;
    const double initial=fuel(),hp=number(definition,"hp");
    Vec2d impact{},second{};
    if(pinch){
        // The outer longitudinal channels in z_pinch() are at +/-23 of
        // the profile's 91 transverse units. The casing is open in between.
        impact={0.,height*23./91.};
    }else if(frame){
        if(diagonal){
            const auto beams=intact_truss_beams(sample,width,height);
            const auto top=std::find_if(beams.begin(),beams.end(),[](const auto& b){
                return b.role==TrussRole::Rail&&b.a.y>0.;
            });
            if(top==beams.end())throw std::runtime_error("Missing Titan upper rail");
            impact=top->a+(top->b-top->a)*.224;
        }else if(crossing){
            const auto beams=intact_truss_beams(sample,width,height);
            const auto post=std::find_if(beams.begin(),beams.end(),[](const TrussBeam& b){
                return b.role==TrussRole::Crossbar&&b.a.x<0.;
            });
            if(post==beams.end())throw std::runtime_error("Missing utility spine crossing");
            impact={post->a.x,0.};
        }
    }else if(upper_vessel){
        const auto shell=propulsion_section_at(definition,{width*.14,height*.195});
        if(std::string_view(shell.name)!="vessel"||shell.index!=2)
            throw std::runtime_error("Missing upper Titan vessel");
        impact=shell.center+Vec2d{-.64*shell.radii.x,.69*shell.radii.y};
        second=shell.center+Vec2d{-.42*shell.radii.x,.85*shell.radii.y};
    }else if(paired_tank)impact={-width*.19,height*.225};
    else if(oblique)impact={-width*.30,height*.40};
    else if(tank)impact={width*.16,-height*.445};
    else impact=vessel?Vec2d{30.,-8.}:Vec2d{-53.,-8.};
    const double diameter=frame?.18:1.2;
    // Five identical hits in either close-up reach the local failure stage.
    // The independent vessel has a smaller local HP budget than the nozzle.
    const double dose=paired?.108:upper_vessel?.068:tank?.019:.032;
    const double energy=dose*std::max(250.,number(definition,"coreDryMassKg",number(definition,"dryMassKg"))*45.);
    const Json point={{"x",impact.x},{"y",impact.y}};
    const Json contact={{"kind","impact"},{"face",oblique?"back":upper_vessel?"top":"bottom"},{"atM",impact.x},{"positionLocalM",point},
                        {"timeS",sim.time},{"diameterM",diameter}};
    auto severity=[](const Json& p){
        double peak=0.;
        if(auto it=p.find("cppSectionDamage");it!=p.end())
            for(const auto& zone:*it)peak=std::max(peak,number(zone,"damage"));
        return peak;
    };
    int hits=0;
    if(pinch||diagonal){
        auto damage_at=[&](Vec2d q,double fraction,double size){
            if(!assembly_part_contains(catalog,sample,q))throw std::runtime_error("Fixture point outside structure");
            Json hit={{"kind","impact"},{"face","top"},{"atM",q.x},{"positionLocalM",{{"x",q.x},{"y",q.y}}},
                      {"timeS",sim.time},{"diameterM",size}};
            if(diagonal)hit["relativeVelocityLocalMS"]={{"x",1.},{"y",-.97}};
            const double work=fraction*std::max(250.,number(definition,"dryMassKg")*45.);
            if(!local_part_damage(catalog,sample,hit,fraction,true))throw std::runtime_error("Missing local damage response");
            record_surface_impact(catalog,sample,hit,work,work);
            ++hits;
        };
        if(diagonal)damage_at(impact,.4,.18);
        else{
            // Both zoom levels replay this exact sequence before setting the camera.
            damage_at({-5.60,impact.y},.135,.76);
            damage_at({-3.30,impact.y},.082,.45);
            damage_at({-.45,impact.y},.160,.92);
            damage_at({1.20,impact.y},.094,.54);
            damage_at({5.18,impact.y},.123,.68);
        }
    }else do{
        impact_damage_at(catalog,sample,energy,PI*diameter*diameter*.25,contact);
        ++hits;
    }while((opened||drive)&&hits<8&&severity(sample)<.9);
    if(paired){
        const auto first=sample.at("cppSectionDamage").front();
        if(!flag(first,"penetrated")||first.contains("frameCuts")||number(first,"damage")<1.)
            throw std::runtime_error("The first opening should reveal a complete frame");
        if(again){
            impact_damage_at(catalog,sample,energy,PI*diameter*diameter*.25,contact);
            ++hits;
            const auto& repeat=sample.at("cppSectionDamage").front();
            if(!repeat.contains("frameCuts")||repeat.at("frameCuts").size()!=1||
               number(first,"openingRadiusM")!=number(repeat,"openingRadiusM"))
                throw std::runtime_error("Repeated contact did not damage the existing opening");
        }
        validate_damage_visual_state(sample);
    }
    if(overlap){
        auto extra=contact;
        extra["atM"]=second.x;
        extra["positionLocalM"]={{"x",second.x},{"y",second.y}};
        if(!local_part_damage(catalog,sample,extra,dose,true))
            throw std::runtime_error("No second upper vessel response");
        record_surface_impact(catalog,sample,extra,energy,energy);
        ++hits;
    }
    // Advance the same resource path used in flight, including tank venting
    // and the feed inventory debit. Reacquire the ship after the simulation.
    sim.refresh_ship_stats(ship);
    sim.paused=false;
    if(turned)ship.state.theta=ship.hold_angle=-PI/3.;
    const double elapsed=oblique?2.3:paired?1.:overlap?5.:upper_vessel?(flash?.28:2.5):.18;
    sim.advance(elapsed);
    sim.paused=true;
    const auto& damaged=subject();
    const auto& current=*sim.player();
    const double health=number(damaged,"health",hp);
    if(!(health>0.&&health<hp)||flag(damaged,"destroyed")||!flag(damaged,"attached",true))
        throw std::runtime_error("Expected surviving local damage: "+mode);
    Json report={{"case",command},{"typeId",type},{"partCount",current.parts.size()},
                 {"ships",sim.ships.size()},{"hits",hits},{"positionLocalM",point},
                 {"health",health},{"maxHealth",hp},{"destroyed",flag(damaged,"destroyed")},
                 {"timeS",sim.time},{"impactSites",damaged.at("cppImpactSites")}};
    Json sites=Json::array();
    if(diagonal){
        const auto& cuts=damaged.at("cppTrussDamage");
        const auto beams=intact_truss_beams(damaged,width,height);
        bool upper=false,spine=false,lower=false;
        for(const auto& cut:cuts){
            const auto& beam=beams.at(size_t(number(cut,"beam")));
            const auto q=beam.a+(beam.b-beam.a)*(.5*(number(cut,"from")+number(cut,"to")));
            sites.push_back({{"x",q.x},{"y",q.y}});
            upper|=beam.role==TrussRole::Rail&&q.y>0.;
            lower|=beam.role==TrussRole::Rail&&q.y<0.;
            spine|=beam.role==TrussRole::Spine;
        }
        if(hits!=1||!upper||!spine||!lower)throw std::runtime_error("Incomplete diagonal damage across Titan truss");
        report["cutCount"]=cuts.size();
        report["trussDamage"]=cuts;
        report["cutUpperRail"]=upper;
        report["cutSpine"]=spine;
        report["cutLowerRail"]=lower;
    }else if(pinch){
        const auto& sections=damaged.at("cppSectionDamage");
        if(sections.size()!=5||damaged.at("cppImpactSites").size()!=sections.size())
            throw std::runtime_error("Expected five distinct upper-channel marks");
        for(const auto& zone:sections){
            if(text(zone,"section")!="frame"||number(zone,"damage")<.002||std::abs(number(zone,"y")-impact.y)>1.e-8)
                throw std::runtime_error("Pinch damage left the upper channel");
            sites.push_back({{"x",number(zone,"x")},{"y",number(zone,"y")}});
        }
        report["sectionCount"]=sections.size();
        report["sectionDamage"]=sections;
        report["peakDamage"]=severity(damaged);
    }else if(frame){
        const auto& cuts=damaged.at("cppTrussDamage");
        if(cuts.size()!=1)throw std::runtime_error("Expected exactly one severed member");
        const auto beams=intact_truss_beams(damaged,width,height);
        const auto& cut=beams.at(size_t(number(cuts.front(),"beam")));
        if(cut.role!=TrussRole::Spine&&!(crossing&&cut.role==TrussRole::Crossbar))
            throw std::runtime_error("Unexpected severed member");
        report["cutCount"]=cuts.size();
        report["trussDamage"]=cuts;
        report["cutMember"]=cut.role==TrussRole::Spine?"spine":"post";
        report["crossing"]=crossing;
    }else{
        const auto& sections=damaged.at("cppSectionDamage");
        const double peak=severity(damaged);
        if(sections.size()!=(overlap?2:1)||peak<=0.||((paired||opened||drive)!=(peak>=.9)))
            throw std::runtime_error("Unexpected damage stage: "+mode);
        report["sectionDamage"]=sections;
        report["sectionCount"]=sections.size();
        report["peakDamage"]=peak;
        if(drive&&text(sections.front(),"section")!="nozzle")
            throw std::runtime_error("Missing damage to Titan nozzle");
        if(tank||vessel){
            const auto& zone=sections.front();
            double rate=tank?number(damaged,"leakKgS"):0.,lost=0.;
            if(vessel)for(const auto& mark:sections){
                if(text(mark,"section")!="vessel"||number(mark,"index")!=(upper_vessel?2:1)||
                   !flag(mark,"penetrated")||number(mark,"lostKg")<=0.)
                    throw std::runtime_error("Daedalus feed vessel did not vent: "+mode);
                rate+=number(mark,"leakKgS");
                lost+=number(mark,"lostKg");
            }
            const double remaining=fuel();
            if(!(initial>remaining&&remaining>0.&&rate>0.))
                throw std::runtime_error("Missing fuel loss from punctured vessel: "+mode);
            report["initialFuelKg"]=initial;
            report["remainingFuelKg"]=remaining;
            report["lostFuelKg"]=initial-remaining;
            report["leakKgS"]=rate;
            if(upper_vessel){
                const double age=sim.time-number(zone,"timeS");
                if(std::abs(age-elapsed)>1.e-7||number(zone,"bufferKg")<=0.||
                   std::abs(initial-remaining-lost)>1.e-5||
                   !(impact.x<number(zone,"cx")&&impact.y>number(zone,"cy")))
                    throw std::runtime_error("Unexpected vent time, inventory or position: "+mode);
                report["vesselIndex"]=number(zone,"index");
                report["impactAgeS"]=age;
                report["initialBufferKg"]=number(zone,"initialBufferKg");
                report["remainingBufferKg"]=number(zone,"bufferKg");
                sites.push_back(point);
                if(overlap){
                    const double spacing=(impact-second).length();
                    if(sections.back().contains("bufferKg")||std::abs(number(sections.back(),"x")-second.x)>1.e-8||
                       std::abs(number(sections.back(),"y")-second.y)>1.e-8||
                       spacing>=number(zone,"openingRadiusM")+number(sections.back(),"openingRadiusM"))
                        throw std::runtime_error("Expected two distinct holes in one shared buffer");
                    report["pairDistanceM"]=spacing;
                    sites.push_back({{"x",second.x},{"y",second.y}});
                }
            }
            if(tank){
                const auto& jets=damaged.at("cppTankFluid").at("lastJets");
                if(jets.empty())throw std::runtime_error("Missing tank jet after vent step");
                report["jets"]=jets;
                if(oblique){
                    const auto& n=jets.front().at("normal");
                    const Vec2d normal{number(n,"x"),number(n,"y")};
                    if((normal-impact/impact.length()).length()>1.e-7)
                        throw std::runtime_error("Sphere vent snapped to an axial face");
                    const auto dir=rotate(normal,current.state.theta+number(damaged,"angle"));
                    report["screenDirection"]={{"x",dir.x},{"y",-dir.y}};
                }
            }
        }
    }
    app.started=true;app.page="flight";app.map_view=false;
    app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["showEffects"]=true;
    app.preferences["showParticles"]=true;
    const auto viewport=app.get_size();
    const double wide_scale=std::min(viewport.x*.74/width,viewport.y*.56/height);
    if(paired){
        app.set_meta("cinematic_clear_screen",true);
        app.preferences["showEffects"]=false;
        app.preferences["showParticles"]=false;
        report["internalCuts"]=again?1:0;
    }
    if(oblique)app.set_meta("cinematic_clear_screen",true);
    const double scale=oblique?viewport.y/83.:paired?viewport.y/28.:(pinch||diagonal)?wide_scale*(close?10.:1.):
                       std::max(1.,std::min(viewport.x/1.8,double(viewport.y)))/(frame?9.:tank?39.:54.);
    const auto& com=current.stats.at("com");
    const Vec2d aim=paired?pressure_opening(damaged.at("cppSectionDamage").front()).at(0.,0.):overlap?(impact+second)*.5:upper_vessel?impact+Vec2d{-7.,7.}:(diagonal||(pinch&&!close))?Vec2d{}:impact;
    const Vec2d focus=rotate({number(damaged,"x")-number(com,"x")+aim.x,
                              number(damaged,"y")-number(com,"y")+aim.y},current.state.theta);
    app.ship_scale=scale;
    app.camera=oblique?focus*.65:paired?focus:Vec2d{focus.x+72./scale,focus.y-54./scale};
    report["pixelsPerM"]=scale;
    if(pinch||diagonal||upper_vessel||paired_tank){
        // Match the Y-up part coordinates and Y-down flight viewport. Save a
        // 2x3 affine transform so captures can be registered in material space.
        const auto basis=rotate({scale,0.},current.state.theta+number(damaged,"angle"));
        const auto offset=rotate({number(damaged,"x")-number(com,"x"),number(damaged,"y")-number(com,"y")},
                                 current.state.theta)-app.camera;
        const Vec2d origin{viewport.x*.5+offset.x*scale,viewport.y*.5-offset.y*scale};
        report["focusLocalM"]={{"x",aim.x},{"y",aim.y}};
        report["zoomRatio"]=scale/wide_scale;
        report["localSitesM"]=sites;
        report["localToScreenPx"]=Json::array({Json::array({basis.x,-basis.y,origin.x}),
                                               Json::array({-basis.y,-basis.x,origin.y})});
        for(const auto& q:sites){
            const double x=number(q,"x"),y=number(q,"y");
            report["screenSitesPx"].push_back({{"x",origin.x+basis.x*x-basis.y*y},
                                              {"y",origin.y-basis.y*x-basis.x*y}});
        }
    }
    app.rebuild();
    app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
    return true;
}
}

bool apply_structures_fixture(MoonFlightApp& app,const std::string& command){
    if(command=="fixture:heavy-layer-damage-armor-hot"||command=="fixture:heavy-layer-damage-armor-cold")
        return damage_armor(app,command,command=="fixture:heavy-layer-damage-armor-hot");
    if(command=="fixture:heavy-layer-damage-internal")return damage_internal(app,command);
    if(command=="fixture:heavy-layer-damage-types"||command=="fixture:heavy-layer-damage-thermal-far"||
       command=="fixture:heavy-layer-damage-thermal-hot"||
       command=="fixture:heavy-layer-damage-thermal-cold"||command=="fixture:heavy-layer-damage-small-pierce"||
       command=="fixture:heavy-layer-damage-micro-pair")return damage_types(app,command);
    const std::string damage_prefix="fixture:heavy-layer-damage-";
    if(command.rfind(damage_prefix,0)==0)return damage_detail(app,command,command.substr(damage_prefix.size()));
    if(command=="fixture:heavy-layer-links"||command=="fixture:heavy-layer-links-close"||
       command=="fixture:heavy-layer-small"){
        const bool close=command=="fixture:heavy-layer-links-close";
        const bool small=command=="fixture:heavy-layer-small";
        const auto viewport=app.get_size();
        const std::string adapter="structural-adapter-";
        const std::string sizes[]{small?"l":"bronto",small?"m":"titan",small?"s":"pinch"};
        const std::string wide[]{sizes[0],sizes[0],sizes[1]},narrow[]{sizes[1],sizes[2],sizes[2]};
        auto frame=[&](const std::string& size){
            if(!small)return "structural-giant-"+size;
            return std::string("structural-steel-girder-xl")+(size=="m"?"":"-"+size);
        };
        std::string link[3];
        auto length=[&](const std::string& type,bool turn){
            return number(app.catalog->parts.at(type),turn?"height":"width");
        };
        double height[3],span[3];
        const double gap=small?2.:6.;
        for(int i=0;i<3;++i){
            link[i]=adapter+wide[i]+"-"+narrow[i];
            height[i]=number(app.catalog->parts.at(link[i]),"height");
            span[i]=length(link[i],false)+(close?0.:length(frame(wide[i]),small)+length(frame(narrow[i]),small));
        }
        // All three adapters retain the same pixels per metre. In the close
        // view the two tall reducers share a row above the short reducer.
        const double full_h=close?std::max(height[0],height[1])+gap+height[2]:
                                  height[0]+height[1]+height[2]+2.*gap;
        const double full_w=close?span[0]+gap+span[1]:std::max({span[0],span[1],span[2]});
        Json parts=Json::array();
        double top=full_h*.5;
        for(int i=0;i<3;++i){
            const auto suffix=std::to_string(i);
            double edge=-span[i]*.5;
            double y=top-height[i]*.5;
            if(close){
                if(i<2)edge=i==0?-full_w*.5:full_w*.5-span[1];
                else y=(height[i]-full_h)*.5;
            }else top-=height[i]+gap;
            auto add=[&](const std::string& type,const std::string& id,bool turn){
                const double w=length(type,turn);
                parts.push_back(make_assembly_part(*app.catalog,type,id+suffix,edge+w*.5,y));
                edge+=w;
            };
            if(!close)add(frame(wide[i]),"p-left-",small);
            add(link[i],"p-link-",false);
            if(!close)add(frame(narrow[i]),"p-right-",small);
        }
        const auto name=small?"加长钢梁 · 跨规格连接":close?"巨型转接架 · 等比例对照":"巨型桁架 · 跨规格连接";
        app.editor->set_blueprint({{"name",name},
                                   {"rootId","p-link-0"},{"parts",parts}});
        app.editor->selection=Json::array();
        app.design_scale=std::min(std::max(1.,viewport.x-870.)/full_w,std::max(1.,viewport.y-260.)/full_h);
        app.design_pan={-38.,14.};
        apply_ui_style(&app,true);
        app.page="assembly";
        app.set_meta("assembly_category",String("structure"));
        app.set_meta("assembly_palette_scroll_structure",0);
        app.set_meta("assembly_external_view",true);
        app.set_meta("assembly_fit_pending",false);
        app.rebuild();
        app.assembly_palette_hover(String::utf8(link[0].c_str()));
        const auto& actual=app.editor->blueprint.at("parts");
        const Json report={{"case",command},{"rootId","p-link-0"},{"parts",actual},{"partCount",actual.size()},
                           {"components",app.catalog->components(actual).size()},
                           {"connections",app.catalog->connections(actual).size()},{"pixelsPerM",app.design_scale}};
        if(actual.size()!=(close?3u:9u)||report["components"]!=3||report["connections"]!=(close?0:6))
            throw std::runtime_error("Invalid cross-size truss assembly");
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    if(command=="fixture:heavy-layer-first"||command=="fixture:heavy-layer-last"||
       command=="fixture:heavy-layer-inner"||command=="fixture:heavy-layer-bare"||
       command=="fixture:heavy-layer-flight"||command=="fixture:heavy-layer-flight-last"){
        const bool inner=command=="fixture:heavy-layer-inner";
        const bool bare=command=="fixture:heavy-layer-bare";
        const bool flight=command=="fixture:heavy-layer-flight"||command=="fixture:heavy-layer-flight-last";
        const bool last=command=="fixture:heavy-layer-last"||command=="fixture:heavy-layer-flight-last";
        const auto viewport=app.get_size();
        const auto frame=app.catalog->default_part("structural-giant-pinch","p-frame",0.,0.);
        const auto& def=app.catalog->definition(frame);
        const double w=number(def,"width"),h=number(def,"height");
        // Use the actual first internal post, where the utility spine and
        // two braces intersect. The tank must sit directly behind the node.
        const auto beams=truss_beams(frame,w,h);
        const auto post=std::find_if(beams.begin(),beams.end(),[](const auto& member){
            return member.role==TrussRole::Crossbar&&member.a.x<0.;
        });
        if(post==beams.end())throw std::runtime_error("Missing interior truss post");
        const double x=post->a.x;
        Json parts=Json::array({frame});
        if(!bare)parts.push_back(app.catalog->default_part("tank-sphere-small","p-sphere",x,0.));
        if(last)std::swap(parts[0],parts[1]);
        if(flight){
            double edge=w*.5;
            auto attach=[&](const char* type,const char* id){
                const double length=number(app.catalog->parts.at(type),"width");
                parts.push_back(app.catalog->default_part(type,id,edge+length*.5,0.));
                edge+=length;
            };
            attach("crew-cabin","p-control");
            attach("battery-5kwh","p-battery");
        }
        const std::string root=flight?"p-control":"p-frame";
        app.editor->set_blueprint({{"name","磁约束主桁架 · 球形储罐"},{"rootId",root},{"parts",parts}});
        app.editor->selection=Json::array();
        const auto& actual=app.editor->blueprint.at("parts");
        const double scale=std::min({28.,std::max(1.,viewport.x-912.)/w,std::max(1.,viewport.y-450.)/h});
        Json report={{"case",command},{"rootId",root},{"parts",actual},{"partCount",actual.size()},
                     {"components",app.catalog->components(actual).size()},{"connections",app.catalog->connections(actual).size()},
                     {"pixelsPerM",scale},{"postX",x},{"external",!inner},{"frameFirst",!last}};
        if(report["components"]!=1||actual.size()!=parts.size()||text(actual.front(),"id")!=text(parts.front(),"id"))
            throw std::runtime_error("Invalid overlapping truss fixture");
        if(flight){
            app.sim->reset(app.editor->blueprint,false);
            auto* ship=app.sim->player();
            if(!ship||app.sim->ships.size()!=1||ship->parts.size()!=parts.size())
                throw std::runtime_error("Disconnected truss and sphere");
            ship->state=circular_state("earth",400,0);
            ship->state.theta=ship->state.omega=ship->hold_angle=0;
            app.sim->paused=true;app.started=true;app.map_view=false;app.page="flight";
            app.flight_drawer="";app.flight_part_id.clear();
            const auto& com=ship->stats.at("com");
            app.ship_scale=scale;
            app.camera={-number(com,"x")+48./scale,-number(com,"y")-120./scale};
            report["ships"]=app.sim->ships.size();
            report["controllable"]=app.sim->controllable(*ship);
            report["runtimeFirst"]=text(ship->parts.front(),"id");
        }else{
            apply_ui_style(&app,true);
            app.page="assembly";
            app.set_meta("assembly_category",String("structure"));
            app.set_meta("assembly_palette_scroll_structure",0);
            app.set_meta("assembly_external_view",!inner);
            app.set_meta("assembly_fit_pending",false);
            app.design_scale=scale;
            app.design_pan={-48.,14.};
        }
        app.rebuild();
        if(!flight)app.assembly_palette_hover(String::utf8("structural-giant-pinch"));
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    if(command=="fixture:heavy-frame-gallery"||command=="fixture:heavy-frame-close"||
       command=="fixture:heavy-frame-detail"||command=="fixture:heavy-frame-stress"){
        const bool close=command=="fixture:heavy-frame-close";
        const bool stress=command=="fixture:heavy-frame-stress";
        const bool single=stress||command=="fixture:heavy-frame-detail";
        const std::string focus=stress?"bronto":"titan";
        const auto root_id="p-beam-"+focus,focus_type="structural-giant-"+focus;
        const auto viewport=app.get_size();
        Json parts=Json::array();
        auto pair=[&](const std::string& family,double left,double y){
            const auto beam="structural-giant-"+family,adapter="structural-adapter-"+family;
            const double length=number(app.catalog->parts.at(beam),"width");
            const double taper=number(app.catalog->parts.at(adapter),"width");
            parts.push_back(app.catalog->default_part(beam,"p-beam-"+family,left+length*.5,y));
            parts.push_back(app.catalog->default_part(adapter,"p-adapter-"+family,left+length+taper*.5,y));
            return length+taper;
        };
        if(single){
            parts.push_back(app.catalog->default_part(focus_type,root_id,0.,0.));
            app.design_scale=stress?28.:44.;
            app.design_pan={30.,14.};
        }else if(close){
            const auto& beam=app.catalog->parts.at("structural-giant-titan");
            const auto& taper=app.catalog->parts.at("structural-adapter-titan");
            const double span=number(beam,"width")+number(taper,"width");
            pair("titan",-span*.5,0.);
            app.design_scale=std::min(std::max(1.,viewport.x-720.)/span,
                                      std::max(1.,viewport.y-260.)/number(beam,"height"));
            app.design_pan={40.,18.};
        }else{
            // Two smaller assemblies share the short upper row. Keep the
            // tall Bronto below the ship information at the same scale.
            pair("titan",-79.,44.5);
            pair("pinch",8.,44.5);
            const double span=pair("bronto",-81.,-18.);
            app.design_scale=std::min(std::max(1.,viewport.x-805.)/span,
                                      std::max(1.,viewport.y-279.)/117.);
            app.design_pan={0.,14.};
        }
        const auto name=single?(stress?"雷龙 · 主桁架特写":"泰坦 · 主桁架特写"):
                               (close?"泰坦 · 主桁架与转接架":"巨型桁架 · 等比例对照");
        app.editor->set_blueprint({{"name",name},{"rootId",root_id},{"parts",parts}});
        app.editor->selection=Json::array();
        apply_ui_style(&app,true);
        app.page="assembly";
        app.set_meta("assembly_category",String("structure"));
        app.set_meta("assembly_palette_scroll_structure",0);
        app.set_meta("assembly_fit_pending",false);
        app.rebuild();
        app.assembly_palette_hover(String::utf8(focus_type.c_str()));
        const Json report={{"case",command},{"rootId",root_id},{"parts",parts},{"partCount",parts.size()},
                           {"components",app.catalog->components(parts).size()},
                           {"connections",app.catalog->connections(parts).size()},
                           {"pixelsPerM",app.design_scale}};
        if(report["connections"]!=parts.size()/2||report["components"]!=(parts.size()+1)/2)
            throw std::runtime_error("Invalid giant truss and adapter pairing");
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    const std::string joint_prefix="fixture:heavy-joint-";
    const bool bank=command=="fixture:heavy-joint-bank"||command=="fixture:heavy-joint-bank-flight";
    if(!bank&&command.rfind(joint_prefix,0)==0){
        const std::string size=command.substr(joint_prefix.size());
        if(size!="s"&&size!="m"&&size!="l")return false;
        const auto axial="structural-decoupler-"+size,radial="structural-radial-"+size;
        const auto& collar=app.catalog->parts.at(axial);
        const auto& saddle=app.catalog->parts.at(radial);
        const double a=number(collar,"width"),b=number(saddle,"width"),h=number(collar,"height");
        // The tall collar stays left of the ship statistics. The low saddle
        // fits below them, with the centre-of-mass marker in the open gap.
        const double gap=b*.40,span=a+gap+b;
        const auto viewport=app.get_size();
        const double left=std::clamp(viewport.x*.15,210.,300.),right=std::clamp(viewport.x*.15,255.,320.);
        const double usable=std::max(1.,viewport.x-left-right-152.);
        app.design_scale=std::min(usable/span,std::max(1.,viewport.y-247.)/h);
        app.design_pan={39.,14.};
        const auto parts=Json::array({
            app.catalog->default_part(axial,"p-collar",-(b+gap)*.5,0.),
            app.catalog->default_part(radial,"p-saddle",(a+gap)*.5,0.)
        });
        const std::string model=size=="s"?"S":size=="m"?"M":"L";
        app.editor->set_blueprint({{"name",model+" · 分离器对照"},{"rootId","p-collar"},{"parts",parts}});
        app.editor->selection=Json::array();
        apply_ui_style(&app,true);
        app.page="assembly";
        app.set_meta("assembly_category",String("separator"));
        app.set_meta("assembly_palette_scroll_separator",0);
        app.set_meta("assembly_fit_pending",false);
        app.rebuild();
        app.assembly_palette_hover(String::utf8(radial.c_str()));
        const Json report={{"case",command},{"parts",parts},{"partCount",parts.size()},
                           {"components",app.catalog->components(parts).size()},
                           {"connections",app.catalog->connections(parts).size()},
                           {"pixelsPerM",app.design_scale}};
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    const bool radial=command=="fixture:heavy-radial"||command=="fixture:heavy-radial-flight";
    const bool armed=command=="fixture:heavy-ready";
    const bool staging_flight=armed||command=="fixture:heavy-released"||command=="fixture:heavy-radial-flight"||
                              command=="fixture:heavy-joint-bank-flight";
    if(radial||staging_flight||bank||command=="fixture:heavy-separation"){
        const auto viewport=app.get_size();
        Json parts=Json::array();
        auto add=[&](const std::string& type,const std::string& id,double x,double y)->Json&{
            parts.push_back(app.catalog->default_part(type,id,x,y));return parts.back();
        };
        if(bank){
            // Face two full-width Titan adapter ends towards the joint.
            // All three standard collars touch both faces, never one another.
            const auto& adapter=app.catalog->parts.at("structural-adapter-titan");
            const double length=number(adapter,"width");
            const double joint=number(app.catalog->parts.at("structural-decoupler-l"),"width");
            const double cabin=number(app.catalog->parts.at("crew-cabin"),"width");
            const double battery=number(app.catalog->parts.at("battery-5kwh"),"width");
            const double end=length+joint*.5;
            add("battery-5kwh","p-battery",-end-cabin-battery*.5,0.)["angle"]=PI;
            add("crew-cabin","p-control",-end-cabin*.5,0.);
            add("structural-adapter-titan","p-base",-(length+joint)*.5,0.)["angle"]=PI;
            add("structural-decoupler-l","p-ring",0.,0.);
            add("structural-decoupler-l","p-upper",0.,8.);
            add("structural-decoupler-l","p-lower",0.,-8.);
            add("structural-adapter-titan","p-load",(length+joint)*.5,0.);
            app.design_scale=std::min(std::max(1.,viewport.x-774.)/(end*2.+cabin+battery),
                                      std::max(1.,viewport.y-302.)/number(adapter,"height"));
            app.design_pan={26.+(cabin+battery)*.5*app.design_scale,14.};
        }else if(radial){
            const auto& tank=app.catalog->parts.at("tank-large");
            const double tw=number(tank,"width"),th=number(tank,"height");
            const double sh=number(app.catalog->parts.at("structural-radial-l"),"height");
            const double engine=number(app.catalog->parts.at("engine-chemical-rl10b2"),"width");
            const double cabin=number(app.catalog->parts.at("crew-cabin"),"width");
            const double battery=number(app.catalog->parts.at("battery-5kwh"),"width");
            add("engine-chemical-rl10b2","p-drive",-(tw+engine)*.5,0.);
            auto& main=add("tank-large","p-main",0.,0.);
            main["tankMaterial"]="metal";main["tankFinish"]="metal";
            main["fuelId"]="liquid-hydrogen";main["fuelKg"]=480.;
            add("crew-cabin","p-control",(tw+cabin)*.5,0.);
            add("battery-5kwh","p-battery",(tw+battery)*.5+cabin,0.);
            for(double side:{1.,-1.}){
                auto& mount=add("structural-radial-l",side>0?"p-upper":"p-lower",0.,side*(th+sh)*.5);
                mount["mirrored"]=side<0;
                auto& aux=add("tank-large",side>0?"p-upper-tank":"p-lower-tank",0.,side*(th+sh));
                aux["fuelId"]="liquid-oxygen";aux["fuelKg"]=1200.;
            }
            app.design_scale=std::min(std::max(1.,viewport.x-774.)/(engine+tw+cabin+battery),
                                      std::max(1.,viewport.y-302.)/(3.*th+2.*sh));
            app.design_pan={26.-(cabin+battery-engine)*.5*app.design_scale,14.};
        }else if(staging_flight){
            double edge=0.;
            auto attach=[&](const char* type,const char* id){
                const double w=number(app.catalog->parts.at(type),"width");
                add(type,id,edge+w*.5,0.);
                edge+=w;
            };
            attach("battery-5kwh","p-battery");
            parts.back()["angle"]=PI;
            attach("crew-cabin","p-control");
            attach("structural-decoupler-m","p-ring");
            attach("structural-square-truss","p-load");
        }else{
            // Radial saddles stack at left. Stand the axial collars beside
            // them, all at the same metres per pixel within each gallery.
            const char* sizes[]={"s","m","l"};
            const double columns[]={.85,2.20,3.80};
            for(int i=0;i<3;++i){
                const std::string saddle=std::string("structural-radial-")+sizes[i];
                const std::string collar=std::string("structural-decoupler-")+sizes[i];
                add(saddle,"p-"+saddle,-2.35,(1-i)*1.8);
                add(collar,"p-"+collar,columns[i],0.);
            }
            app.design_scale=std::min(std::max(1.,viewport.x-950.)/9.3,std::max(1.,viewport.y-290.)/6.);
            app.design_pan={-48.,8.};
        }
        const auto name=bank?"泰坦 · 三联分离器":radial?"侧挂分离器 · 双副油箱":
                        staging_flight?"轴向分离 · 释放载荷":"分离器 · 侧挂与轴向";
        app.editor->set_blueprint({{"name",name},{"rootId",staging_flight||radial||bank?std::string("p-control"):text(parts.front(),"id")},{"parts",parts}});
        app.editor->selection=Json::array();
        Json report={{"case",command},{"parts",parts},{"partCount",parts.size()},
                     {"components",app.catalog->components(parts).size()},
                     {"connections",app.catalog->connections(parts).size()}};
        if(bank){
            report["bankSize"]=std::count_if(parts.begin(),parts.end(),[](const Json& part){
                return text(part,"typeId")=="structural-decoupler-l";
            });
            if(report["components"]!=1||report["connections"]!=8||report["bankSize"]!=3)
                throw std::runtime_error("Disconnected parallel separator bank");
        }
        if(!staging_flight){
            apply_ui_style(&app,true);
            app.page="assembly";
            app.set_meta("assembly_category",String("separator"));
            app.set_meta("assembly_palette_scroll_separator",0);
            app.set_meta("assembly_fit_pending",false);
            app.rebuild();
            app.assembly_palette_hover(String::utf8(bank?"structural-decoupler-l":radial?"structural-radial-l":"structural-radial-m"));
        }else{
            app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;
            app.sim->reset(app.editor->blueprint,false);
            auto* ship=app.sim->player();
            if(!ship||app.sim->ships.size()!=1)throw std::runtime_error("Disconnected staging fixture");
            ship->state=circular_state("earth",400,0);
            ship->state.t=app.sim->time;
            ship->state.theta=ship->state.omega=ship->hold_angle=0;
            app.started=true;app.map_view=false;app.page="flight";app.sim->paused=true;
            app.flight_drawer="thermal";
            app.rebuild();
            auto* list=Object::cast_to<OptionButton>(app.screen->find_child("FlightSeparators",true,false));
            if(!list||list->get_item_count()!=(bank?4:radial?3:2))throw std::runtime_error("Missing status separator picker");
            list->emit_signal("item_selected",1);
            if(list->get_selected()!=1||String(list->get_item_metadata(1))!=String(radial?"p-upper":"p-ring"))
                throw std::runtime_error("Incorrect stage selected");
            auto* release=Object::cast_to<Button>(app.screen->find_child("FlightRelease",true,false));
            if(!release||release->is_disabled())throw std::runtime_error("Missing release control");
            if(bank){
                if(!release->get_text().ends_with(String::utf8("×3")))throw std::runtime_error("Missing linked release count");
                report["releaseLabel"]=std::string(release->get_text().utf8().get_data());
            }
            report["selected"]=radial?"p-upper":"p-ring";
            if(!armed){
                release->emit_signal("pressed");
                app.sim->settings["realtimeBudget"]=false;
                app.sim->paused=false;
                app.sim->advance(.28);
                app.sim->paused=true;
                app.flight_drawer="";
                app.rebuild();
            }
            ship=app.sim->player();
            if(!ship||app.sim->ships.size()!=(armed?1u:2u))throw std::runtime_error("Incorrect post-release hull count");
            int halves=0,retained_halves=0,lower_parts=0;
            bool load_found=false;
            double left=1e9,right=-1e9,top=-1e9,bottom=1e9;
            report["loadParts"]=0;
            for(const auto& hull:app.sim->ships){
                const bool retained=hull.id==ship->id;
                if(!retained)report["loadParts"]=hull.parts.size();
                const auto& com=hull.stats.at("com");
                const Vec2d origin{(hull.state.x-ship->state.x)*1000.,(hull.state.y-ship->state.y)*1000.};
                for(const auto& part:hull.parts){
                    const auto id=text(part,"id");
                    if(part.contains("separationHalf")){
                        if(!flag(part,"separationSpent")||number(part,"separationHalf")!=(retained?-1.:1.))
                            throw std::runtime_error("Separator half on wrong hull");
                        ++halves;
                        if(retained)++retained_halves;
                    }
                    if(id==(radial?"p-upper-tank":"p-load"))load_found=retained==armed;
                    if((id=="p-lower"||id=="p-lower-tank")&&retained&&!flag(part,"separationSpent"))++lower_parts;
                    const auto& def=app.catalog->definition(part);
                    const auto center=origin+rotate({number(part,"x")-number(com,"x"),number(part,"y")-number(com,"y")},hull.state.theta);
                    left=std::min(left,center.x-number(def,"width")*.5);
                    right=std::max(right,center.x+number(def,"width")*.5);
                    top=std::max(top,center.y+number(def,"height")*.5);
                    bottom=std::min(bottom,center.y-number(def,"height")*.5);
                }
            }
            const int per_hull=armed?0:bank?3:1;
            if(!load_found||halves!=2*per_hull||retained_halves!=per_hull||(radial&&lower_parts!=2))
                throw std::runtime_error("Invalid staged payload or half count");
            app.ship_scale=std::min(std::max(1.,viewport.x-820.)/(right-left),std::max(1.,viewport.y-430.)/(top-bottom));
            app.camera={(left+right)*.5+(armed?0.:110.)/app.ship_scale,(top+bottom)*.5-50./app.ship_scale};
            report["ships"]=app.sim->ships.size();report["spent"]=halves>0;report["halves"]=halves;
            if(bank){report["retainedHalves"]=retained_halves;report["loadHalves"]=halves-retained_halves;}
            report["retainedParts"]=ship->parts.size();report["controllable"]=app.sim->controllable(*ship);
            report["time"]=app.sim->time;
            if(radial)report["lowerAttached"]=lower_parts==2;
        }
        report["pixelsPerM"]=staging_flight?app.ship_scale:app.design_scale;
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    if(command=="fixture:heavy-pinch"||command=="fixture:heavy-titan"||
       command=="fixture:heavy-bronto"||command=="fixture:heavy-detail"||command=="fixture:heavy-flight"){
        const bool flight=command=="fixture:heavy-flight", detail=command=="fixture:heavy-detail";
        const std::string family=command=="fixture:heavy-titan"?"titan":command=="fixture:heavy-bronto"?"bronto":"pinch";
        const std::string drive=family=="pinch"?"engine-z-pinch":"engine-daedalus-"+family;
        const std::string girder="structural-giant-"+family,adapter="structural-adapter-"+family;
        const auto& engine=app.catalog->parts.at(drive);
        // Join the manufactured end faces directly. Keep the drive/beam
        // interface at local x=0 for both the overview and the close-up.
        const double length=number(engine,"width");
        double station=-length;
        Json parts=Json::array();
        auto attach=[&](const std::string& type,const std::string& id){
            const double width=number(app.catalog->parts.at(type),"width");
            parts.push_back(app.catalog->default_part(type,id,station+width*.5,0.));
            station+=width;
        };
        attach(drive,"p-drive");
        attach(girder,"p-giant");
        attach(adapter,"p-adapter");
        attach("structural-square-truss-l","p-square");
        if(flight){
            attach("crew-cabin","p-control");
            attach("battery-5kwh","p-battery");
        }
        app.editor->set_blueprint({{"name","重型钢桁架 · "+text(engine,"name")},
                                   {"rootId",flight?"p-control":"p-giant"},{"parts",parts}});
        app.editor->selection=Json::array();
        const auto viewport=app.get_size();
        Json report={{"case",command},{"parts",parts},{"partCount",parts.size()},
                     {"components",app.catalog->components(parts).size()},
                     {"connections",app.catalog->connections(parts).size()}};
        if(flight){
            app.sim->reset(app.editor->blueprint,false);
            auto* ship=app.sim->player();
            if(!ship)throw std::runtime_error("Heavy truss fixture has no command ship");
            ship->state=circular_state("earth",400,0);
            ship->state.theta=ship->state.omega=ship->hold_angle=0;
            app.sim->paused=true;app.started=true;app.map_view=false;app.page="flight";
            app.flight_drawer="";app.flight_part_id.clear();
            const auto& com=ship->stats.at("com");
            app.ship_scale=std::max(1.,viewport.x-440.)/(station+length);
            app.camera={(station-length)*.5-number(com,"x")+120./app.ship_scale,
                        -number(com,"y")-70./app.ship_scale};
            report["ships"]=app.sim->ships.size();
            report["controllable"]=app.sim->controllable(*ship);
        }else{
            // Apply only to this screenshot's live controls, without writing preferences.
            apply_ui_style(&app,true);
            app.page="assembly";
            app.set_meta("assembly_category",String("structure"));
            app.set_meta("assembly_fit_pending",false);
            const double left=detail?-23.:-length;
            app.design_scale=std::min(std::max(1.,viewport.x-748.)/(station-left),
                                      std::max(1.,viewport.y-276.)/number(engine,"height"));
            app.design_pan={20.-(station+left)*.5*app.design_scale,family=="titan"?0.:65.};
            report["pixelsPerM"]=app.design_scale;
        }
        app.rebuild();
        if(!flight)app.assembly_palette_hover(String::utf8((detail?adapter:girder).c_str()));
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    const bool services=command=="fixture:truss-detail";
    const bool context=command=="fixture:truss-context";
    if (context || services || command=="fixture:truss-gallery" || command=="fixture:truss-joined" || command=="fixture:truss-flight") {
        const bool gallery=command=="fixture:truss-gallery", flight=command=="fixture:truss-flight";
        Json parts=Json::array();
        auto add=[&](const std::string& type,const std::string& id,double x,double y,bool horizontal=false){
            auto part=app.catalog->default_part(type,id,x,y);
            if(horizontal)part["angle"]=PI/2;
            parts.push_back(std::move(part));
        };
        if(context){
            // Separate metal propellant tanks and a side-mounted service
            // battery leave both structural bays fully visible.
            add("engine-chemical-rl10b2","p-drive",-6.9,0.);
            auto tank=[&](const char* id,const char* fuel,double x,double kg){
                add("tank-small",id,x,0.);
                auto& t=parts.back();
                t["tankMaterial"]="metal";t["tankFinish"]="metal";
                t["fuelId"]=fuel;t["fuelKg"]=kg;
            };
            tank("p-oxygen","liquid-oxygen",-3.83,588.);
            tank("p-hydrogen","liquid-hydrogen",-1.83,100.);
            add("structural-steel-girder","p-steel",.67,0.,true);
            add("structural-square-truss","p-square",3.67,0.);
            add("crew-cabin","p-control",7.07,0.);
            add("battery-5kwh","p-battery",.67,1.705);
        }else if(services){
            add("structural-steel-girder","p-steel",-1.32,0.);
            add("structural-square-truss","p-square",1.50,0.);
        }else if(gallery){
            // Constant metres per pixel for all twelve pieces. Leave the
            // top right clear for the live assembly statistics.
            const char* sizes[]={"-s","","-l"};
            const double tubeX[]={-11.75,-9.,-4.}, squareX[]={.5,3.25,8.25};
            const double girderX[]={7.,9.,12.5}, xlY[]={-1.8,-4.,-7.75};
            for(int i=0;i<3;++i){
                const std::string suffix=sizes[i];
                add("structural-tube-frame"+suffix,"p-long"+suffix,tubeX[i],4.5);
                add("structural-square-truss"+suffix,"p-square"+suffix,squareX[i],4.5);
                add("structural-steel-girder"+suffix,"p-steel"+suffix,girderX[i],-5.5);
                add("structural-steel-girder-xl"+suffix,"p-xl"+suffix,-3.5,xlY[i],true);
            }
        }else{
            add("structural-square-truss","p-square",6.,0.);
            add("structural-tube-frame-s","p-long",0.,-2.25);
            add("structural-steel-girder-l","p-steel",0.,4.);
            add("structural-steel-girder-xl","p-xl",0.,0.,true);
            add("structural-square-truss","p-left",-6.,0.);
            add("probe-1u","p-control",-7.55,0.);
        }
        app.editor->set_blueprint({{"name",context?"钢梁装配对照":gallery?"加固框架  ·  钢结构":"模块化桁架"},{"rootId",gallery?"p-square":"p-control"},{"parts",parts}});
        app.editor->selection=Json::array();
        app.page=flight?"flight":"assembly";
        app.set_meta("assembly_category",String("structure"));
        app.set_meta("assembly_fit_pending",false);
        app.design_scale=gallery?40:66;app.design_pan=gallery?Vec2d{-62.,0.}:Vec2d{0.,100.};
        if(services){app.design_scale=194;app.design_pan=Vec2d{-90.,94.};}
        if(context){app.design_scale=67.5;app.design_pan=Vec2d{18.,67.};}
        if (flight) {
            app.sim->reset(app.editor->blueprint,false);
            auto ship=app.sim->player();
            ship->state.theta=0; ship->state.omega=0;
            app.sim->paused=true;app.started=true;app.map_view=false;app.ship_scale=76;app.camera={};
            app.preferences["showShadows"]=true;
        }
        app.rebuild();
        if(!flight) app.assembly_palette_hover((services||context)?String("structural-steel-girder"):String("structural-steel-girder-xl"));
        auto report=Json{{"case",command},{"parts",parts},{"components",app.catalog->components(parts).size()},
                         {"connections",app.catalog->connections(parts).size()}};
        if(flight)report["ships"]=app.sim->ships.size();
        app.set_meta("fixture_verification",String::utf8(report.dump().c_str()));
        return true;
    }
    const bool blueprint=command=="fixture:structures-frame-editor";
    const bool selected=command=="fixture:structures-frames-selected";
    if(!blueprint&&!selected&&command!="fixture:structures-frames")return false;
    Json parts=Json::array(),inventory=Json::array();std::string chosen;
    for(int i=0;i<3;++i){auto tank=app.catalog->default_part("tank-small","p-structure-core-"+std::to_string(i),(i-1)*4.,0);auto frame=app.catalog->default_part("armor-frame","p-structure-frame-"+std::to_string(i));fit_armor_frame(*app.catalog,frame,tank);parts.push_back(tank);
        edit_armor_frame(*app.catalog,frame,parts,"extrude",{{"side",-1},{"lengthM",.65},{"diameterM",i==0?0:1.}});
        edit_armor_frame(*app.catalog,frame,parts,"extrude",{{"side",1},{"lengthM",.65},{"diameterM",i==0?0:1.}});
        if(i>0)frame["armor"]=Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",10},{"gapMm",0}},{{"id","a2"},{"materialId","M-02"},{"thicknessMm",5},{"gapMm",30}},{{"id","a3"},{"materialId","M-14"},{"thicknessMm",5},{"gapMm",30}}});
        if(i==2){armor_frame_damage(frame,{-.35,.5},.22,.7);armor_frame_damage(frame,{.35,-.5},.25,1.1);frame["frameTornRight"]=true;}
        inventory.push_back(frame);parts.push_back(frame);if(i==1)chosen=text(frame,"id");
    }
    app.editor->set_blueprint({{"name","独立框架 · 完整蒙皮 · 分层破口"},{"rootId","p-structure-core-1"},{"parts",parts}});
    app.sim->reset(app.editor->blueprint,false);auto reference=app.sim->player()->stats["com"];auto bench=circular_state("earth",400,0);bench.theta=bench.omega=0;for(auto& ship:app.sim->ships){ship.state=bench;ship.state.x+=(number(ship.stats["com"],"x")-number(reference,"x"))/1000;ship.state.y+=(number(ship.stats["com"],"y")-number(reference,"y"))/1000;}app.sim->paused=true;app.started=true;app.map_view=false;app.ship_scale=76;app.camera={};app.flight_drawer="";app.flight_part_id.clear();
    app.page=blueprint?"assembly":"flight";app.editor->select(chosen);app.design_scale=100;app.design_pan={};app.set_meta("assembly_fit_pending",false);app.preferences["showEffects"]=true;app.preferences["showShadows"]=false;
    if(selected){app.flight_part_id="p-structure-core-1";app.flight_drawer="parts";}
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"frames",inventory},{"runtimeShips",app.sim->ships.size()},{"imposedLocalDamage",true}}.dump().c_str()));app.rebuild();return true;
}
}
