#include "blueprint_performance.hpp"
#include "flight_performance.hpp"
#include "fragment_performance.hpp"
#include "core/armor_frame.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/debris.hpp"
#include "core/navigation.hpp"
#include "core/collision.hpp"
#include "celestial_fixtures.hpp"
#include "airburst_fixtures.hpp"
#include "armor_material_picker.hpp"
#include "impact_ejecta_fixtures.hpp"
#include "designer_parity_fixtures.hpp"
#include "designer_interaction_test.hpp"
#include "tank_fixtures.hpp"
#include "panel_fixtures.hpp"
#include "nuclear_crew_fixtures.hpp"
#include "effects_update_fixtures.hpp"
#include "projectile_contact_fixtures.hpp"
#include "tank_fluid_fixtures.hpp"
#include "infrared_fixtures.hpp"
#include "armor_surface_fixtures.hpp"
#include "frame_visual_geometry.hpp"
#include "combat_fixtures.hpp"
#include "fragment_material_fixtures.hpp"
#include "radar_scope_fixtures.hpp"
#include "equipment_update_fixtures.hpp"
#include "rtg_reference_fixtures.hpp"
#include "kkv_reference_fixtures.hpp"
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
using namespace moonflight;
namespace godot {
namespace {
Json collision_fixture_audit(MoonFlightApp& app){
    double maximum=0;size_t overlapping=0,pairs=0;auto alive=[](const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);};
    for(size_t i=0;i<app.sim->ships.size();++i)for(size_t j=i+1;j<app.sim->ships.size();++j){const auto& a=app.sim->ships[i];const auto& b=app.sim->ships[j];if(a.crashed||b.crashed)continue;Vec2d anchor{a.state.x,a.state.y};auto transformed=[&](const Ship& ship,const Json& part){auto rings=part_collision_geometry(*app.catalog,part,true);Vec2d cm{number(ship.stats["com"],"x"),number(ship.stats["com"],"y")},delta{(ship.state.x-anchor.x)*1000,(ship.state.y-anchor.y)*1000};for(auto& ring:rings)for(auto& q:ring)q=rotate(q-cm,ship.state.theta)+delta;return rings;};for(const auto& p:a.parts)if(alive(p))for(const auto& q:b.parts)if(alive(q)){auto left=transformed(a,p),right=transformed(b,q);for(const auto& aa:left)for(const auto& bb:right){++pairs;SurfaceContact contact;if(convex_surface_contact(aa,bb,contact,0)&&contact.depth>0){++overlapping;maximum=std::max(maximum,contact.depth);}}}}
    return {{"kind","actual convex collision geometry after simulation"},{"bodyCount",app.sim->ships.size()},{"maxPenetrationM",maximum},{"overlappingConvexPairs",overlapping},{"narrowPhasePairs",pairs}};
}
void fixture_evidence(MoonFlightApp& app,const Json& value){app.set_meta("fixture_verification",String::utf8(value.dump().c_str()));}

// Frozen, deterministic lab snapshots. Drive the normal damage, shell mesh
// and fragment drawing paths without moving the camera as the mass changes.
void armor_lab_snapshot(MoonFlightApp& app,const std::string& kind){
    const bool early=kind=="lab-armor-early",dense=kind=="lab-armor-dense",late=kind=="lab-armor-late"||dense;
    const bool blank=kind=="lab-armor-blank",cutaway=kind=="lab-armor-cutaway";
    const bool shards=blank||cutaway||kind=="lab-armor-covered";
    if(!shards&&!early&&!late)throw std::invalid_argument("Unknown armor lab snapshot: "+kind);
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=5.;
    auto frame=app.catalog->default_part("armor-frame","p1");
    frame["frameNodes"]=default_armor_frame_nodes(4.6,2.);
    frame["armor"]=Json::array({
        {{"id","a1"},{"materialId","MAT-061"},{"thicknessMm",5.2},{"gapMm",0.}},
        {{"id","a2"},{"materialId","MAT-045"},{"thicknessMm",1.9},{"gapMm",50.}},
        {{"id","a3"},{"materialId","M-14"},{"thicknessMm",5.},{"gapMm",50.}}});
    if(dense)for(int i=4;i<=8;++i)
        frame["armor"].push_back({{"id","a"+std::to_string(i)},{"materialId","M-14"},{"thicknessMm",.5},{"gapMm",0.}});
    Json design={{"name",dense?"八层装甲 · 连续弹孔压力测试":"三层装甲 · 外壳遮挡与孔位检查"},{"rootId","p1"},{"parts",Json::array({frame})}};
    const int count=dense?155:early?3:late?43:0;
    const double outer=frame_surface_radius(frame,dense?7:2,0.,1);
    Json recent=Json::array(),debris=Json::array(),proof={{"case",kind},{"syntheticSnapshot",true},
        {"hits",count},{"outerRadiusM",outer},{"cutaway",cutaway},{"insideFragment",shards&&!blank}};
    for(int i=0;i<count;++i){
        // Three old upper-edge hits are isolated on the left. Further hits
        // age them out of the transient effect queue on both sides.
        const int n=i-3;
        const double x=i<3?-1.96+.19*i:dense?-1.16+.044*(n/2)+.008*(n%2):-1.16+.17*(n/2)+.04*(n%2);
        const double y=i<3||n%2==0?outer:-outer;
        const double radius=i<3?.037+.004*i:dense?.014+.002*(i%4):.019+.004*(i%4);
        armor_frame_damage(frame,{x,y},radius,1.);
        if(recent.size()==32)recent.erase(recent.begin());
        recent.push_back({{"frameLocal",true},{"penetrated",true},{"kind","impact"},{"face",y>0?"top":"bottom"},
            {"x",x},{"y",y},{"radiusM",radius},{"timeS",.02*i},{"temperatureK",285.}});
    }
    if(count){
        frame["cppImpactSites"]=recent;
        const auto& cuts=armor_frame_openings(frame);
        if(int(cuts.size())!=count)throw std::runtime_error("Lost permanent plate openings");
        proof["openings"]=cuts.size();proof["recentMarks"]=recent.size();
        // Save exact geometry of the three old holes to compare captures
        // independently of shading, antialiasing and the new, adjacent marks.
        Json retained=Json::array();
        for(const auto& ring:frame_visual_openings(frame,2)){
            if(ring.empty()||ring.front().x>=-1.38)continue;
            Json outline=Json::array();
            for(const auto& v:ring)outline.push_back({v.x,v.y});
            retained.push_back(std::move(outline));
        }
        if(retained.size()!=3)throw std::runtime_error("Missing old holes in the cladding mesh");
        proof["oldContours"]=std::move(retained);
    }
    if(shards){
        // Keep the same two records and report text in the blank control.
        // Only the location of the large shard changes, to far off screen.
        auto source=app.catalog->default_part("tank-medium","tank-source");
        source["fuelKg"]=0.;
        auto shard=[&](const char* id,double x,double y,double angle,double r){
            State s{};s.x=x*.001;s.y=1.e9+y*.001;s.theta=angle;s.t=app.lab_elapsed;
            Json polygon=Json::array({{{"x",-r},{"y",-.42*r}},{{"x",.14*r},{"y",-.65*r}},
                {{"x",r},{"y",.22*r}},{{"x",-.48*r},{"y",.68*r}}});
            auto piece=state_to_json(s);
            piece.update(Json{{"s",state_to_json(s)},{"id",id},{"typeId","tank-medium"},{"ownerId","lab-target"},
                {"sourcePartId","tank-source"},{"sourceTypeId","tank-medium"},{"fragmentSource",source},
                {"cppFragment",true},{"attached",false},{"destroyed",false},{"age",.7},{"temperatureK",285.},
                {"fragmentPolygon",polygon},{"fragmentOriginX",0.},{"fragmentOriginY",0.},
                {"fragmentMassKg",3.},{"fragmentRadiusM",1.1*r},{"health",1.}});
            debris.push_back(std::move(piece));
        };
        shard("lab-shard-inner",blank?40.:-.31,.04,.24,.81);
        shard("lab-shard-outer",2.65,.16,-.38,.21);
    }
    Json parts=Json::array({frame});
    const auto mass=app.catalog->mass_properties(parts);
    State state{};state.x=number(mass.at("com"),"x")*.001;state.y=1.e9+number(mass.at("com"),"y")*.001;
    state.t=app.lab_elapsed;
    const auto pose=state_to_json(state);
    Json bodies=Json::array({{{"id","lab-target"},{"parts",parts},{"mass",mass},{"state",pose},{"crashed",false}}});
    Json report={{"status","固定画面检查"},{"time",app.lab_elapsed},{"live",true},{"parts",parts},
        {"bodies",bodies},{"state",pose},{"events",Json::array()},{"projectiles",Json::array()},{"debris",debris}};
    app.lab_parameters={{"mode","impact"},{"kind","ciws-phalanx"},{"face","top"},{"fireMode","continuous"},
        {"targetPartId","p1"},{"blueprint",design},{"sourceBlueprint",design},{"lastReport",std::move(report)}};
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String("gun"));
    app.set_meta("lab_cutaway",cutaway);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",212.);app.set_meta("lab_view_pan",Vector2());
    proof["fragmentRecords"]=debris.size();
    fixture_evidence(app,proof);
}
}
// Deterministic development fixtures are reachable through explicit CLI actions.
// They use the same editors/simulation/weapons as the interactive application.
bool apply_performance_fixture(MoonFlightApp& app,String command){
    if(!command.begins_with("fixture:"))return false;
    auto args=OS::get_singleton()->get_cmdline_user_args();bool enabled=false;for(const auto& arg:args)if(arg=="--benchmark-seconds"||arg=="--self-test"||arg=="--capture-ui")enabled=true;
    if(!enabled)throw std::invalid_argument("Performance fixtures require --benchmark-seconds or --self-test");
    auto kind=std::string(command.substr(8).utf8().get_data());
    if(apply_combat_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_flight_performance_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_fragment_performance_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_radar_scope_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_equipment_update_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_rtg_reference_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_kkv_reference_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_fragment_material_fixture(app,kind)||apply_armor_surface_fixture(app,kind)||apply_infrared_fixture(app,kind)||apply_tank_fluid_fixture(app,kind)||apply_projectile_contact_fixture(app,kind)||apply_effects_update_fixture(app,kind)||apply_nuclear_crew_fixture(app,kind)||apply_panel_fixture(app,kind)||apply_tank_fixture(app,kind)||apply_celestial_fixture(app,kind)||apply_airburst_fixture(app,kind)||apply_armor_material_fixture(app,kind)||apply_impact_ejecta_fixture(app,kind)||apply_designer_parity_fixture(app,kind)||apply_designer_interaction_fixture(app,kind)){app.set_meta("performance_fixture",command);return true;}
    if(apply_blueprint_performance_fixture(app,kind)){}else if(kind=="assembly60"){
        Json parts=Json::array();std::vector<std::string> types={"tank-small","battery-5kwh","rcs-hydrazine-180mm","solar-panel","structural-side-plate"};
        for(int i=0;i<60;++i)parts.push_back(app.catalog->default_part(i==0?"crew-cabin":types[size_t(i)%types.size()],"p-fixture-"+std::to_string(i),(i%15-7)*1.6,(i/15-1.5)*1.6));
        app.editor->set_blueprint({{"name","60部件原生装配基准"},{"rootId","p-fixture-0"},{"parts",parts}});app.design_scale=28;app.design_pan={};app.page="assembly";
    }else if(kind=="rcs-nodes"||kind=="rcs-plume"){
        auto project=make_part_project("rcs");project["metadata"]["name"]="RCS 材质与尾焰编辑基准";
        app.set_meta("designer_initialized",true);app.set_meta("designer_gate",false);app.set_meta("designer_playing",kind=="rcs-plume");app.designer->set_project(project);app.set_meta("designer_tab",kind=="rcs-nodes"?String("nodes"):String("animation"));app.set_meta("designer_material",String::utf8(text(project,"materialId").c_str()));app.design_scale=300;app.design_pan={};app.page="designer";
    }else if(kind.rfind("visual-",0)==0){
        auto design=app.catalog->presets[kind=="visual-ntr"?4:0];
        if(kind=="visual-methane")for(auto& p:design["parts"]){auto cat=text(app.catalog->definition(p),"category");if(cat=="engine")for(const auto& d:app.catalog->parts.items())if(text(d.value(),"category")=="engine"&&text(d.value(),"fuelId")=="lox-methane"&&text(d.value(),"engineId").find("general")!=std::string::npos){p["typeId"]=d.key();p["fuelId"]="lox-methane";p["engineId"]=d.value()["engineId"];break;}if(cat=="tank"&&text(p,"fuelId")=="liquid-rp1")p["fuelId"]="liquid-methane";}
        if(kind=="visual-armor"||kind=="visual-budget")for(auto& p:design["parts"])if(text(app.catalog->definition(p),"category")=="tank"&&text(p,"fuelId")!="liquid-hydrazine"){p["tankFrame"]=true;p["armor"]=Json::array({{{"id","visual-armor"},{"materialId","M-14"},{"thicknessMm",6},{"gapMm",15}}});}
        app.editor->set_blueprint(design);app.sim->reset(app.editor->blueprint,false);auto* own=app.sim->player();own->state=circular_state("earth",400,kind=="visual-night"?PI:0);own->state.theta=.65;own->hold_angle=.65;
        app.page="flight";app.started=true;app.map_view=false;app.camera={};app.ship_scale=22;app.flight_drawer="";
        if(kind=="visual-rp1"||kind=="visual-methane"||kind=="visual-ntr"){app.sim->engine_latched=true;app.sim->throttle=1;app.sim->advance(.12);}
        if(kind=="visual-rcs"){app.sim->input_lateral=1;app.sim->advance(.1);}
        if(kind=="visual-thermal"||kind=="visual-thermal-crew"){app.sim->advance(.1);app.flight_drawer="thermal";}
        if(kind=="visual-engine"){app.ship_scale=90;auto cm=own->stats["com"];for(const auto& p:own->parts)if(text(app.catalog->definition(p),"category")=="engine"){app.camera=rotate(Vec2d{number(p,"x")-number(cm,"x"),number(p,"y")-number(cm,"y")},own->state.theta);break;}}
        if(kind=="visual-budget"||kind=="visual-budget-crew"){app.page="assembly";app.set_meta("assembly_budget_open",true);}
        if(kind=="visual-map"||kind=="visual-moon"){app.map_view=true;app.map_focus=kind=="visual-map"?"earth":"moon";app.span_km=kind=="visual-map"?23000:6000;if(kind=="visual-moon")own->state=circular_state("moon",100,0);app.sim->refresh_prediction();}
        if(kind=="visual-eclipse"){double t=(PI-2.1)/std::sqrt((MU_EARTH+MU_MOON)/std::pow(EARTH_MOON_DISTANCE,3));app.sim->time=t;own->state=circular_state("moon",100,0);auto b0=body("moon",0),bt=body("moon",t);own->state.x+=bt.x-b0.x;own->state.y+=bt.y-b0.y;own->state.vx+=bt.vx-b0.vx;own->state.vy+=bt.vy-b0.vy;own->state.t=t;app.map_view=true;app.map_focus="moon";app.span_km=6000;app.sim->refresh_prediction();}
        app.sim->paused=true;app.paused_before_menu=true;update_systems(*app.sim,0);
    }else if(kind.rfind("fx-",0)==0){
        app.preferences["showEffects"]=kind!="fx-off";app.preferences["showParticles"]=kind!="fx-off";app.preferences["simplePlumes"]=false;app.preferences["showShadows"]=true;
        Json parts=Json::array();auto add=[&](std::string type,std::string id,double x,double y){parts.push_back(app.catalog->default_part(type,id,x,y));};add("crew-cabin-long","p-fx-crew",0,0);add("tank-medium","p-fx-tank",-5,0);add("battery-5kwh","p-fx-battery",0,3);add("radiator-panel","p-fx-radiator",4,0);add("battery-5kwh","p-fx-led",0,-3);
        if(kind=="fx-stress"){parts=Json::array();for(int i=0;i<60;++i)parts.push_back(app.catalog->default_part(i==0?"crew-cabin":i%2?"tank-small":"battery-5kwh","p-fx-"+std::to_string(i),(i%15-7)*1.7,(i/15-1.5)*2.2));}
        if(kind=="fx-leak"||kind=="fx-leak-powerless"){auto tank=app.catalog->default_part("tank-medium","p-fx-tank");if(kind=="fx-leak-powerless")tank["fuelKg"]=50.;parts=Json::array({tank});}
        if(kind=="fx-breakup-crew")parts=Json::array({app.catalog->default_part("crew-cabin-long","p-fx-crew")});
        app.editor->set_blueprint({{"name","Damage effects visual fixture"},{"rootId",text(parts[0],"id")},{"parts",parts}});app.sim->reset(app.editor->blueprint,false);auto* ship=app.sim->player();auto initial_state=ship->state,view_state=circular_state("earth",400,0);for(auto& body:app.sim->ships){body.state.x+=view_state.x-initial_state.x;body.state.y+=view_state.y-initial_state.y;body.state.vx+=view_state.vx-initial_state.vx;body.state.vy+=view_state.vy-initial_state.vy;}for(auto& body:app.sim->ships){auto before=body.stats;
        for(auto& p:body.parts){auto d=app.catalog->definition(p);auto category=text(d,"category");bool all=kind=="fx-overview"||kind=="fx-off"||kind=="fx-stress";
            if((all||kind=="fx-leak"||kind=="fx-leak-powerless"||kind=="fx-hole")&&category=="tank")impact_damage_at(*app.catalog,p,number(d,"hp")*20,.02,{{"face","top"},{"atM",0},{"diameterM",.28},{"kind","impact"},{"timeS",0}});
            if((all||kind=="fx-battery")&&text(p,"id")=="p-fx-battery"){p["thermalRunaway"]=true;p["electronicsFailed"]=true;p["temperatureK"]=900;p["chargeWh"]=0;}
            if(kind=="fx-stress"&&number(d,"capacityWh")>0){p["thermalRunaway"]=true;p["electronicsFailed"]=true;p["temperatureK"]=1000;}
            if((all||kind=="fx-heat")&&category=="thermal")p["temperatureK"]=1200;
            if(all&&category=="crew")impact_damage_at(*app.catalog,p,number(d,"hp")*20,.02,{{"face","bottom"},{"atM",.6},{"diameterM",.15},{"kind","impact"},{"timeS",0}});
            if((kind=="fx-breakup"&&category=="tank")||(kind=="fx-breakup-crew"&&category=="crew"))impact_damage_at(*app.catalog,p,1e9,.02,{{"face","front"},{"atM",0},{"diameterM",.3},{"kind","impact"},{"timeS",0}});
        }emit_destroyed_debris(*app.sim,body,before);}
        if(kind=="fx-leak"||kind=="fx-leak-powerless"){auto* tank=app.sim->player();double fuel_before=number(tank->parts[0],"fuelKg");auto initial=tank->state;app.sim->settings["realtimeBudget"]=false;app.sim->advance(.24);auto expected=rk4(initial,app.sim->time-initial.t);fixture_evidence(app,{{"case",kind},{"bodies",app.sim->ships.size()},{"hasController",app.sim->controllable(*tank)},{"powerWh",number(tank->stats,"energyWh")},{"fuelLostKg",fuel_before-number(tank->parts[0],"fuelKg")},{"lastLeakThrustN",number(tank->runtime,"lastLeakThrustN")},{"lastLeakAccelerationMS2",number(tank->runtime,"lastLeakAccelerationMS2")},{"reactionDeltaVMS",std::hypot(tank->state.vx-expected.vx,tank->state.vy-expected.vy)*1000}});}
        else {advance_debris(*app.sim,.24);app.sim->time=.24;for(auto& body:app.sim->ships)body.state=rk4(body.state,.24);}
        app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.camera={};app.ship_scale=kind=="fx-stress"?28:kind=="fx-leak"||kind=="fx-leak-powerless"?75:kind=="fx-breakup-crew"?80:38;app.flight_drawer="";
        if(kind=="fx-collision"){auto a=app.catalog->default_part("crew-cabin","p-collision-a"),b=app.catalog->default_part("crew-cabin","p-collision-b",8,0);app.sim->reset({{"name","Independent collision"},{"rootId","p-collision-a"},{"parts",Json::array({a,b})}},false);for(int i=0;i<2;++i)app.sim->ships[i].state={i?.003:-.003,1e9,i?-.004:.004,0,0,0,0};app.sim->settings["realtimeBudget"]=false;app.sim->advance(.5);app.sim->paused=true;app.ship_scale=60;fixture_evidence(app,collision_fixture_audit(app));}
        if(kind=="fx-breakup-crew"){Json types=Json::array();double mass=0;size_t fragments=0;for(const auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){++fragments;mass+=number(piece,"fragmentMassKg");if(std::find(types.begin(),types.end(),piece["sourceTypeId"])==types.end())types.push_back(piece["sourceTypeId"]);}fixture_evidence(app,{{"case",kind},{"physicalFragments",fragments},{"fragmentMassKg",mass},{"sourceTypes",types}});}
        if(kind=="fx-lab-hole"||kind=="fx-lab-breakup"){app.page="lab";app.rebuild();app.laboratory_action("source_plate");auto target=app.catalog->default_part("tank-small","p-lab");target["fuelKg"]=0;app.lab_parameters["blueprint"]={{"name","Damage replay fixture"},{"rootId","p-lab"},{"parts",Json::array({target})}};app.lab_parameters["targetPartId"]="p-lab";app.lab_parameters["kind"]="sphere";app.lab_parameters["mode"]="impact";app.lab_parameters["widthM"]=app.lab_parameters["heightM"]=.15;app.lab_parameters["massKg"]=kind=="fx-lab-hole"?.02:100.;app.lab_parameters["speedMS"]=kind=="fx-lab-hole"?500.:3000.;app.lab_parameters["recordTimeline"]=true;app.lab_parameters["lastReport"]=laboratory_trial(*app.catalog,app.lab_parameters);app.lab_elapsed=number(app.lab_parameters["lastReport"],"time");if(kind=="fx-lab-breakup")for(const auto& frame:app.lab_parameters["lastReport"]["timeline"])if(!frame.value("debris",Json::array()).empty()&&number(frame["debris"][0],"age")>.08){app.lab_elapsed=number(frame,"time");break;}app.lab_running=false;}
    }else if(kind=="collision-proxies"||kind=="collision-rcs"){
        app.cancel_laboratory();app.lab_running=false;Json parts=Json::array();
        auto add=[&](const std::string& type,const std::string& id,double x,double y){parts.push_back(app.catalog->default_part(type,id,x,y));};
        add("rcs-hydrazine-180mm","p-proxy-small",kind=="collision-rcs"?0:-3,kind=="collision-rcs"?0:1.5);
        if(kind=="collision-proxies"){add("rcs-hydrazine-180mm","p-proxy-turned",-1,1.5);parts.back()["angle"]=PI/2;parts.back()["mirrored"]=true;add("rcs-mmh-nto-260mm","p-proxy-heavy",1,1.5);add("tank-small","p-proxy-tank",-2,-1);add("solar-panel","p-proxy-panel",3.5,-1);parts.back()["panelCount"]=4;}
        auto blueprint=app.catalog->normalize_blueprint({{"name","简化碰撞体检查"},{"rootId","p-proxy-small"},{"parts",parts}});
        app.lab_parameters={{"blueprint",blueprint},{"sourceBlueprint",blueprint},{"targetPartId","p-proxy-small"},{"mode","impact"},{"kind","block"},{"massKg",1.},{"speedMS",100.},{"widthM",.1},{"heightM",.1},{"materialId","M-14"}};
        app.page="lab";app.started=true;app.map_view=false;app.sim->paused=true;app.paused_before_menu=true;
        app.set_meta("lab_source",String("blueprint"));app.set_meta("lab_boxes",true);app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",kind=="collision-rcs"?500.:65.);app.set_meta("lab_view_pan",Vector2());
        Json proof={{"case",kind},{"parts",Json::array()}};for(const auto& part:blueprint["parts"]){auto physical=part_collision_geometry(*app.catalog,part,false),surface=part_surface_geometry(*app.catalog,part,false);size_t pv=0,sv=0;for(const auto& ring:physical)pv+=ring.size();for(const auto& ring:surface)sv+=ring.size();proof["parts"].push_back({{"id",text(part,"id")},{"type",text(part,"typeId")},{"physicalShapes",physical.size()},{"physicalVertices",pv},{"surfaceShapes",surface.size()},{"surfaceVertices",sv}});}fixture_evidence(app,proof);
    }else if(kind=="collision-capsule"){
        app.sim->reset(app.catalog->presets[0],false);Simulation detached(app.catalog.get());auto tank=app.catalog->default_part("tank-large","p-collision-tank");tank["fuelKg"]=500;detached.reset({{"name","独立燃料罐"},{"rootId","p-collision-tank"},{"parts",Json::array({tank})}},false);auto loose=*detached.player();auto* own=app.sim->player();own->state.theta=0;own->state.y=1e9;own->state.vx=own->state.vy=own->state.omega=0;loose.state=own->state;loose.state.x+=.002;loose.state.y-=.006;loose.state.theta=1.2;loose.state.vy=.003;app.sim->ships.push_back(loose);app.sim->settings["realtimeBudget"]=false;app.sim->advance_local_vacuum(1.4);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=42;app.camera={};app.preferences["showPartBoxes"]=true;fixture_evidence(app,collision_fixture_audit(app));
    }else if(kind.rfind("shadow-",0)==0){
        app.preferences["showShadows"]=kind.find("-off")==std::string::npos;app.editor->set_blueprint(app.catalog->presets[0]);app.editor->selection=Json::array();app.sim->reset(app.editor->blueprint,false);app.sim->player()->state=circular_state("earth",400,0);app.sim->player()->state.theta=.45;app.sim->paused=true;app.started=true;app.page=kind.find("flight")!=std::string::npos?String("flight"):String("assembly");app.ship_scale=42;app.design_scale=42;app.design_pan={};app.map_view=false;
    }else if(kind.rfind("armor-",0)==0){
        auto a=app.catalog->default_part("crew-cabin","p-armor-a"),b=app.catalog->default_part("tank-small","p-armor-b",-4,0);a["crewFrame"]=true;b["tankFrame"]=true;a["tankGroupId"]=b["tankGroupId"]="tg-armor-preview";if(kind!="armor-empty")a["armor"]=b["armor"]=Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}},{{"id","a2"},{"materialId","M-02"},{"thicknessMm",5},{"gapMm",100}}});app.editor->set_blueprint({{"name","独立框架装甲编辑对照"},{"rootId","p-armor-a"},{"parts",Json::array({a,b})}});for(const auto& candidate:app.editor->blueprint["parts"])if(is_armor_frame(candidate)){app.editor->select(text(candidate,"id"));break;}app.page="assembly";app.set_meta("assembly_budget_open",true);app.set_meta("assembly_category",String("crew"));app.rebuild();app.set_meta("assembly_armor_layer",1);app.rebuild();
        if(kind=="armor-eight")for(int i=2;i<8;++i)app.action("assembly_armor_add");if(kind=="armor-trial"){app.action("assembly_armor_trial_toggle");app.action("assembly_armor_test");}if(kind=="armor-materials")app.action("assembly_armor_sources");
        if(kind=="armor-controls"||kind=="armor-trial"||kind=="armor-materials"){app.set_meta("assembly_armor_scroll",kind=="armor-controls"?540:kind=="armor-trial"?1400:1200);app.rebuild();}
    }else if(kind=="workshop-drag"||kind=="workshop-crew"||kind=="workshop-armor"||kind=="workshop-tabs"){
        app.page="assembly";auto design=app.catalog->presets[0];if(kind=="workshop-armor")for(auto& p:design["parts"])if(text(app.catalog->definition(p),"category")=="tank"){p["tankFrame"]=true;p["armor"]=Json::array({{{"id","a-show"},{"materialId","M-11"},{"thicknessMm",5},{"gapMm",50}},{{"id","a-show2"},{"materialId","M-02"},{"thicknessMm",20},{"gapMm",100}}});}app.editor->set_blueprint(design);app.set_meta("assembly_category",kind=="workshop-tabs"?String("components"):kind=="workshop-crew"?String("crew"):String("tank"));app.rebuild();
        if(kind=="workshop-crew")for(const auto& p:app.editor->blueprint["parts"])if(text(app.catalog->definition(p),"category")=="crew"){app.editor->select(text(p,"id"));app.assembly_palette_hover(String::utf8(text(p,"typeId").c_str()));break;}
    }else if(kind=="lab-armor-early"||kind=="lab-armor-late"||kind=="lab-armor-blank"||
             kind=="lab-armor-covered"||kind=="lab-armor-cutaway"||kind=="lab-armor-dense"){
        armor_lab_snapshot(app,kind);
    }else if(kind.rfind("lab-capsule-",0)==0){
        app.page="lab";
        app.rebuild();
        const bool before=kind=="lab-capsule-start",cold=kind=="lab-capsule-cold",dry=kind=="lab-capsule-dry";
        const bool close=before||cold||kind=="lab-capsule-hot";
        const std::string id=kind=="lab-capsule-small"?"tank-small":kind=="lab-capsule-large"?"tank-large":"tank-medium";
        auto tank=app.catalog->default_part(id,"p1");
        if(dry)tank["fuelKg"]=0.;
        auto& params=app.lab_parameters;
        params["blueprint"]={{"name","Capsule QA"},{"rootId","p1"},{"parts",Json::array({tank})}};
        params["sourceBlueprint"]=params.at("blueprint");
        params["targetPartId"]="p1";
        params["mode"]="laser";
        params["face"]="top";
        params["angleDeg"]=45.;
        params["offsetM"]=0.;
        params["laserId"]="large";
        params["distanceKm"]=1.;
        params["durationS"]=3.;
        params["continuousLaser"]=!cold;
        params["recordTimeline"]=false;
        app.set_meta("lab_source",String("imported"));
        app.set_meta("lab_particles",true);
        app.rebuild();
        LaboratorySession bench(*app.catalog,params);
        bench.advance(before?.25:cold?12.:close?3.:15.,0);
        auto report=bench.report(false);
        const auto& part=report.at("parts").at(0);
        const auto& sites=part.at("cppImpactSites");
        const auto& mark=sites.front();
        const auto& fluid=part.value("cppTankFluid",Json::object());
        const auto count=fluid.value("holes",Json::array()).size();
        const double lost=number(tank,"fuelKg")-number(part,"fuelKg");
        if(flag(part,"destroyed")||!flag(part,"attached",true)||number(part,"health")<=0.||
           !report.at("debris").empty()||!flag(mark,"tankMelt")||flag(mark,"penetrated")==before||
           (before?count!=0:count==0)||(dry||before?std::abs(lost)>1.e-9:lost<=0.))
            throw std::runtime_error("Unexpected cylinder skin, fluid or debris state");
        const auto state=state_from_json(report.at("state"));
        auto focus=Vec2d{state.x*1000.,(state.y-1.e9)*1000.};
        if(close)focus=focus+rotate({number(mark,"x"),number(mark,"y")},state.theta);
        const double zoom=close?1500.:id=="tank-large"?141.:180.;
        app.set_meta("lab_view_scale",zoom);
        app.set_meta("lab_auto_frame",false);
        app.set_meta("lab_view_pan",Vector2(float(-focus.x*zoom),float(focus.y*zoom+(close?0.:34.))));
        app.lab_elapsed=bench.time();
        app.lab_running=false;
        report["live"]=true;
        params["lastReport"]=report;
        fixture_evidence(app,{{"case",kind},{"part",id},{"timeS",bench.time()},{"holes",count},
            {"firstRadiusM",number(mark,"radiusM")},{"open",flag(mark,"penetrated")},{"lostKg",lost},
            {"health",number(part,"health")},{"destroyed",flag(part,"destroyed")},{"debris",report["debris"].size()}});
    }else if(kind=="lab-sphere-lit"||kind=="lab-sphere-far"||kind=="lab-sphere-edit"){
        app.page="lab";
        app.rebuild();
        auto tank=app.catalog->default_part("tank-sphere-large","p1");
        auto& params=app.lab_parameters;
        params["blueprint"]={{"name","球形储罐照射显示验证"},{"rootId","p1"},{"parts",Json::array({tank})}};
        params["sourceBlueprint"]=params.at("blueprint");
        params["targetPartId"]="p1";
        params["mode"]="laser";
        params["face"]="top";
        params["angleDeg"]=45.;
        params["offsetM"]=0.;
        params["laserId"]="large";
        params["distanceKm"]=500.;
        params["durationS"]=10.;
        params["continuousLaser"]=true;
        params["recordTimeline"]=false;
        app.set_meta("lab_auto_frame",true);
        app.set_meta("lab_source",String("imported"));
        app.rebuild();
        // Exercise the UI callback without rebuilding the hint between edits.
        auto hint=[&](){
            auto* l=Object::cast_to<Label>(app.screen->find_child("LabLightEstimate",true,false));
            if(!l)throw std::runtime_error("No distance estimate");
            return std::string(l->get_text().utf8().get_data());
        };
        const auto outside=hint();
        app.laboratory_numeric(1.,"distanceKm");
        const auto inside=hint();
        app.laboratory_numeric(500.,"distanceKm");
        if(outside.find("0 W")==std::string::npos||inside==outside||hint()!=outside)
            throw std::runtime_error("Stale lab preview after changing distance");
        if(kind=="lab-sphere-lit")app.laboratory_numeric(1.,"distanceKm");
        LaboratorySession bench(*app.catalog,params);
        bench.advance(.5,0);
        auto report=bench.report(false);
        const auto& light=report.at("laser");
        const bool lit=kind=="lab-sphere-lit";
        if(lit!=(!report.at("beams").empty())||lit!=(number(light,"onTargetPowerW")>0.))
            throw std::runtime_error("Sphere display test has unexpected contact");
        report["live"]=true;
        params["lastReport"]=report;
        app.lab_elapsed=bench.time();
        app.lab_running=false;
        if(kind=="lab-sphere-edit"){
            app.laboratory_numeric(1.,"distanceKm");
            if(params.contains("lastReport")||hint()!=inside)
                throw std::runtime_error("Previous test retained after edit");
        }
        fixture_evidence(app,{{"case",kind},{"timeS",app.lab_elapsed},{"previewUpdated",true},
                             {"status",text(light,"status")},{"beams",report["beams"].size()},
                             {"power",number(light,"onTargetPowerW")},{"estimate",hint()}});
    }else if(kind.rfind("lab-",0)==0&&kind!="lab-laser-active"&&kind!="lab-report"&&kind!="lab-unlimited"){
        app.page="lab";app.rebuild();if(kind=="lab-ship")app.laboratory_action("source_blueprint");else app.laboratory_action("source_plate");app.laboratory_action("armor_double");if(kind=="lab-laser"){app.set_meta("lab_weapon_family",String("laser"));app.lab_parameters["mode"]="laser";app.lab_parameters["durationS"]=1.;}if(kind=="lab-gun"){app.set_meta("lab_weapon_family",String("gun"));app.lab_parameters["kind"]="ciws-phalanx";app.lab_parameters["fireMode"]="continuous";app.lab_parameters["fireDurationS"]=1.;}if(kind=="lab-impact"||kind=="lab-projectile"){app.lab_parameters["recordTimeline"]=true;app.lab_parameters["speedMS"]=100.;app.lab_parameters["lastReport"]=laboratory_trial(*app.catalog,app.lab_parameters);app.lab_elapsed=number(app.lab_parameters["lastReport"],"time");app.lab_running=false;if(kind=="lab-projectile")for(const auto& frame:app.lab_parameters["lastReport"]["timeline"])if(!frame["projectiles"].empty()){app.lab_elapsed=number(frame,"time");break;}}
    }else if(kind=="laboratory"){
        app.page="lab";app.rebuild();app.laboratory_action("armor_double");app.laboratory_action("run");
    }else if(kind=="lab-laser-active"||kind=="lab-report"||kind=="lab-unlimited"){
        app.page="lab";app.rebuild();app.laboratory_action("source_plate");auto plate=app.catalog->default_part("tank-small","p-lab");plate["fuelKg"]=0;plate["tankFrame"]=true;plate["armor"]=Json::array({{{"id","a-lab"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});app.lab_parameters["blueprint"]={{"name","原生激光照射验证"},{"rootId","p-lab"},{"parts",Json::array({plate})}};app.lab_parameters["sourceBlueprint"]=app.lab_parameters["blueprint"];app.lab_parameters["targetPartId"]="p-lab";app.lab_parameters["mode"]="laser";app.lab_parameters["laserId"]="large";app.lab_parameters["distanceKm"]=.03;app.lab_parameters["durationS"]=1.;app.lab_parameters["continuousLaser"]=kind!="lab-unlimited";app.lab_parameters["recordTimeline"]=false;LaboratorySession bench(*app.catalog,app.lab_parameters);bench.advance(kind=="lab-unlimited"?20.:kind=="lab-report"?.8:.2,0);auto report=bench.report(false);report["live"]=true;app.lab_parameters["lastReport"]=report;app.lab_elapsed=bench.time();app.lab_running=false;app.set_meta("lab_view_scale",kind=="lab-report"?190.:70.);app.set_meta("lab_auto_frame",false);fixture_evidence(app,{{"case",kind},{"timeS",bench.time()},{"beams",report["beams"].size()},{"absorbedJ",number(report["laser"],"absorbedJ")},{"sourceEnergyJ",number(report,"sourceEnergyJ")},{"surfaceTemperatureK",number(report["laser"],"surfaceTemperatureK")},{"sourceActive",bench.source_active()},{"bodyCount",report["bodies"].size()}});
    }else if(kind=="orbit-hohmann"||kind=="orbit-budget"){
        app.sim->reset(app.catalog->presets[1],false);app.sim->player()->state=circular_state("earth",400,-.35);app.sim->target_id="";
        double r1=R_EARTH+400,r2=R_EARTH+1400,a=(r1+r2)/2,departure=351,arrival=departure+PI*std::sqrt(a*a*a/MU_EARTH);
        auto n=maneuver_add_node(*app.sim,departure);maneuver_edit_node(*app.sim,text(n,"id"),{{"prograde",kind=="orbit-budget"?5000.:(std::sqrt(MU_EARTH*(2/r1-1/a))-std::sqrt(MU_EARTH/r1))*1000}});
        if(kind=="orbit-hohmann"){auto second=maneuver_add_node(*app.sim,arrival,text(n,"id"));maneuver_edit_node(*app.sim,text(second,"id"),{{"prograde",(std::sqrt(MU_EARTH/r2)-std::sqrt(MU_EARTH*(2/r2-1/a)))*1000}});}
        app.map_view=true;app.map_focus="earth";app.camera={};app.span_km=23000;app.page="flight";app.started=true;app.sim->paused=true;app.paused_before_menu=true;app.flight_drawer="";app.set_meta("navigation_selected",true);app.sim->refresh_prediction();
    }else if(kind=="flight-ui"){
        app.sim->reset(app.catalog->presets[0],true);std::string selected;for(auto& ship:app.sim->ships)if(flag(ship.runtime.value("combatAI",Json::object()),"eligible")){selected=ship.id;ship.faction="friendly";ship.ai=false;ship.runtime["combatAI"]["eligible"]=false;ship.runtime["combatAI"]["active"]=false;break;}
        if(!selected.empty())app.sim->switch_player(selected);app.sim->player()->state.theta=1.1;app.sim->player()->hold_angle=1.1;update_systems(*app.sim,0);app.page="flight";app.started=true;app.sim->paused=true;app.map_view=false;app.camera={};app.ship_scale=18;
    }else if(kind=="orbit-map"||kind=="orbit-node"||kind=="orbit-contact"||kind=="orbit-impact"||kind=="orbit-passive"||kind=="orbit-select"||kind=="orbit-history"){
        app.sim->reset(app.catalog->presets[1],false);auto original=*app.sim->player();
        for(int index=0;index<2;++index){auto other=original;other.name="隐藏的型号与装备";other.faction=index?"neutral":"enemy";other.ai=false;other.runtime.erase("combatAI");other.runtime.erase("maneuverPlan");other.runtime.erase("sensorTracks");other.runtime.erase("radar");
            int i=0;for(auto& part:other.parts)part["id"]="p-orbit-capture-"+std::to_string(index)+"-"+std::to_string(i++);other.id=text(other.parts[0],"id");other.blueprint["rootId"]=other.id;other.blueprint["parts"]=other.parts;other.connections=app.catalog->connections(other.parts);other.state=circular_state("earth",400,index?.05:.65);app.sim->ships.push_back(other);
        }
        for(auto& ship:app.sim->ships)for(auto& part:ship.parts)part["radarDetectionAngleDeg"]=360;
        update_systems(*app.sim,0);app.sim->target_id="ship:"+app.sim->ships[1].id;
        if(kind=="orbit-passive"){
            app.sim->ships[1].runtime["radarLockKey"]="ship:"+app.sim->player_id;app.sim->player()->runtime["radarEnabled"]=false;app.sim->player()->runtime["sensorTracks"]=Json::object();update_systems(*app.sim,0);
        }else{
            radar_lock_target(*app.sim,app.sim->player_id,app.sim->target_id);double end=number(app.sim->player()->runtime["radar"],"predictionIntervalS",24)+1;
            app.sim->time=end;for(auto& ship:app.sim->ships)ship.state=conic_state_at(ship.state,end);update_systems(*app.sim,0);
        }
        if(kind=="orbit-history")app.sim->player()->runtime["displayedForeignOrbitKeys"]=Json::array({app.sim->target_id});
        if(kind=="orbit-select"||kind=="orbit-history")app.sim->target_id="";
        app.map_view=true;app.map_focus="earth";app.camera={};app.span_km=23000;app.page="flight";app.started=true;app.sim->paused=true;app.paused_before_menu=true;app.flight_drawer="";
        if(kind=="orbit-node"||kind=="orbit-impact"){auto n=maneuver_add_node(*app.sim,app.sim->time+180);maneuver_edit_node(*app.sim,text(n,"id"),{{"prograde",kind=="orbit-impact"?-1400.:300.},{"radial",kind=="orbit-impact"?0.:80.}});app.set_meta("navigation_selected",true);}
        app.sim->refresh_prediction();
    }else if(kind=="combat"){
        app.sim->reset(app.catalog->presets[0],true);std::vector<std::string> military;for(const auto& ship:app.sim->ships)if(flag(ship.runtime.value("combatAI",Json::object()),"eligible"))military.push_back(ship.id);
        if(military.size()<2)throw std::runtime_error("Combat fixture needs two military traffic ships");State at=app.sim->player()->state;app.sim->player()->state.x+=15;
        auto* own=app.sim->ship(military[0]);own->faction="friendly";own->runtime["combatAI"]["eligible"]=false;own->runtime["combatAI"]["active"]=false;own->ai=false;own->state=at;own->state.theta=0;own->hold_angle=0;app.sim->switch_player(own->id);
        auto* enemy=app.sim->ship(military[1]);enemy->state=at;enemy->state.x+=3;enemy->state.theta=PI;enemy->hold_angle=PI;app.sim->target_id="ship:"+enemy->id;own->target_id=app.sim->target_id;
        update_systems(*app.sim,0);mark_enemy(*app.sim,enemy->id,true);set_enemy_ai(*app.sim,enemy->id,true);for(auto& p:own->parts){const auto& d=app.catalog->definition(p);if(d.contains("gunId")){p["gunMode"]="auto";p["gunFiring"]=true;}if(d.contains("laserId")){p["laserMode"]="auto";p["laserFiring"]=true;}}
        app.sim->mode="hold";app.map_view=false;app.camera={};app.page="flight";app.started=true;app.sim->paused=false;
    }else throw std::invalid_argument("Unknown performance fixture: "+kind);
    app.set_meta("performance_fixture",command);app.rebuild();
    if(kind=="visual-budget-crew"||kind=="visual-thermal-crew")if(auto* chart=app.screen->find_child("Demand_crew",true,false)){auto* inner=chart->get_parent();if(inner&&inner->get_parent())if(auto* outer=Object::cast_to<ScrollContainer>(inner->get_parent()->get_parent()))outer->set_deferred("scroll_vertical",100000);}
    if(kind=="workshop-drag"){app.assembly_palette_type="tank-small";app.assembly_palette_press={45,130};app.assembly_palette_pointer=app.canvas->get_global_rect().get_center()+Vector2(0,100);}
    if(kind=="orbit-contact"||kind=="orbit-select"){auto selected=kind=="orbit-select"?"ship:"+app.sim->ships[1].id:app.sim->target_id;auto c=known_contact(*app.sim,selected);auto p=c.value("state",Json::object());auto base=app.map_reference()+app.camera;double scale=std::min(app.get_size().x,app.get_size().y)/app.span_km;app.show_contact_menu(String::utf8(selected.c_str()),app.get_size()*.5+Vector2(float((number(p,"x")-base.x)*scale),float(-(number(p,"y")-base.y)*scale)));}
    return true;
}
}
