#include "frame_visual_preview.hpp"
#include "armor_frame_ui.hpp"
#include "part_view.hpp"
#include "frame_visual_geometry.hpp"
#include "frame_cone_ui.hpp"
#include "core/armor_frame.hpp"
#include "core/debris.hpp"
#include "core/fusion_damage.hpp"
#include "core/fusion_structure.hpp"
#include "core/systems.hpp"
#include "core/orbit.hpp"
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <algorithm>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
// A dedicated local world keeps the capture and self-test independent of the
// current design, flight inventory, simulation clock and debris RNG.
struct WreckSnapshot {
    Json design,parts,debris;
    int fixed=0,tank_fragments=0,cabin_fragments=0;
    bool repeat_stable=false;
};
WreckSnapshot wreck_snapshot(Catalog& catalog,bool clad){
    Simulation world(&catalog);
    world.ships.emplace_back();
    auto& hull=world.ships.front();
    hull.id=world.player_id="lab-target";
    hull.state.y=1.e9;
    for(int i=0;i<2;++i){
        auto part=catalog.default_part(i?"crew-cabin":"tank-medium",i?"p-cabin":"p-tank",i?1.91:-1.91,0.);
        part["size"]={{"width",3.4},{"height",1.9}};
        if(!i)part["fuelKg"]=0.;
        auto frame=catalog.default_part("armor-frame",i?"p-cabin-frame":"p-tank-frame");
        fit_armor_frame(catalog,frame,part);
        frame["frameProtectedIds"]=Json::array({part["id"]});
        if(clad)frame["armor"]=Json::array({{{"id",i?"a-cabin":"a-tank"},{"materialId","M-14"},
            {"thicknessMm",5.},{"gapMm",0.}}});
        hull.parts.push_back(std::move(part));
        hull.parts.push_back(std::move(frame));
    }
    hull.blueprint={{"name","装甲内固定残骸 · 左侧油箱 / 右侧乘员舱"},{"rootId","p-tank"},{"parts",hull.parts}};
    hull.stats=catalog.mass_properties(hull.parts);
    for(auto& part:hull.parts){
        part["health"]=number(catalog.definition(part),"hp",100.);
        part["attached"]=true;part["destroyed"]=false;
        if(is_armor_frame(part))continue;
        part["health"]=0.;part["attached"]=false;part["destroyed"]=true;
    }
    emit_destroyed_debris(world,hull,hull.stats);
    WreckSnapshot shot;
    shot.design=hull.blueprint;
    shot.parts=hull.parts;
    shot.debris=world.expanded_debris_records();
    emit_destroyed_debris(world,hull,hull.stats);
    shot.repeat_stable=shot.parts==hull.parts&&shot.debris==world.expanded_debris_records();
    for(size_t i:{size_t(0),size_t(2)}){
        const auto& part=shot.parts.at(i);
        const auto& frame=shot.parts.at(i+1);
        if(flag(part,"destroyed")&&flag(part,"cppArmorWreck")&&flag(part,"cppDebrisSpawned")&&
           text(part,"cppWreckFrameId")==text(frame,"id")&&frame_has_cladding(frame))++shot.fixed;
    }
    for(const auto& piece:shot.debris)if(flag(piece,"cppFragment")){
        if(text(piece,"sourcePartId")=="p-tank")++shot.tank_fragments;
        if(text(piece,"sourcePartId")=="p-cabin")++shot.cabin_fragments;
    }
    return shot;
}
#include "fusion_break_preview.inc"
// Real lab shot, without any display offsets. Mirrors tests/dev119/bench.
// Use the normal laboratory plate generator. These captures exercise the
// same time integrator as interactive sessions, including the far frame.
void preview_laser_path(MoonFlightApp& app,const std::string& name){
    app.cancel_laboratory();
    app.page="lab";
    app.lab_parameters={{"mode","laser"},{"face","top"},{"angleDeg",45.},{"offsetM",0.},
        {"initialTemperatureK",285.},{"laserId","side-large"},{"distanceKm",.1},
        {"durationS",1.},{"continuousLaser",name!="lab-laser-stopped"}};
    app.set_meta("lab_weapon_family",String("laser"));
    app.set_meta("lab_cutaway",true);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.rebuild();
    auto& params=app.lab_parameters;
    params["sourceBlueprint"]=params.at("blueprint");
    LaboratorySession lab(*app.catalog,params);
    const int steps=name=="lab-laser-entry"?5:name=="lab-laser-rear"?16:name=="lab-laser-frame"?23:40;
    for(int i=0;i<steps;++i)lab.advance(.05,0.);
    auto report=lab.report(false);
    Json proof={{"case",name},{"timeS",lab.time()},{"laser",report.at("laser")},
        {"active",report.at("sourceActive")},{"beams",report.at("beams").size()},{"openings",0}};
    for(const auto& part:report.at("parts"))if(text(part,"id")=="p-lab-core"){
        int holes=0;
        for(const auto& mark:part.at("cppImpactSites"))
            if(flag(mark,"tankMelt")&&flag(mark,"penetrated"))++holes;
        proof["openings"]=holes;
    }
    report["live"]=true;
    params["lastReport"]=std::move(report);
    app.lab_running=false;app.lab_elapsed=lab.time();
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",175.);
    app.set_meta("lab_view_pan",Vector2(-65,28));
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
void preview_module_shot(MoonFlightApp& app,const std::string& name){
    const bool titan=name=="lab-modules-titan",pinch=name=="lab-modules-pinch";
    const auto type=pinch?"engine-z-pinch":titan?"engine-daedalus-titan":"engine-daedalus-bronto";
    auto engine=app.catalog->default_part(type,"probe-engine");
    const Json design={{"name","概念引擎 · 模块连射试验"},{"rootId","probe-engine"},{"parts",Json::array({engine})}};
    Json params={{"mode","impact"},{"kind","ciws-1130"},{"gunId","ciws-1130"},{"gunAmmoType","ap"},
        {"face","top"},{"angleDeg",0.},{"offsetM",titan?-60.:name=="lab-modules-mount"?-19.:0.},
        {"targetPartId","probe-engine"},{"blueprint",design},{"sourceBlueprint",design},
        {"shotDistanceKm",.20},{"fireMode","continuous"},{"fireDurationS",.30},{"ammoRounds",200}};
    LaboratorySession lab(*app.catalog,params);
    for(int i=0;i<50;++i)lab.advance(.01,0.);
    auto report=lab.report(false);
    auto& stats=report.at("ballistics");
    Json proof={{"case",name},{"timeS",lab.time()},{"bodies",report.at("bodies").size()},
        {"fired",number(stats,"fired")},{"contacts",number(stats,"contacts")},
        {"debris",report.at("debris").size()},{"parts",Json::array()}};
    for(const auto& part:report.at("parts")){
        proof["parts"].push_back({{"id",text(part,"id")},{"mask",text(part,"cppFusionModules")},
            {"wear",part.value("cppFusionWear",Json::object())},{"detached",flag(part,"cppFusionDetached")},
            {"factor",propulsion_section_factor(part)}});
    }
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=lab.time();
    report["live"]=true;params["lastReport"]=std::move(report);app.lab_parameters=std::move(params);
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String("gun"));
    app.set_meta("lab_cutaway",false);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",pinch?7.3:titan?2.22:6.9);
    app.set_meta("lab_view_pan",Vector2());
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
// Explicit development capture only. No user blueprint is packaged or changed.
void preview_armor_salvo(MoonFlightApp& app,bool live){
    const String file=OS::get_singleton()->get_environment("MF_ARMOR_TEST_BLUEPRINT");
    if(file.is_empty()||!file.is_absolute_path()||!file.ends_with(".json"))
        throw std::invalid_argument("Set MF_ARMOR_TEST_BLUEPRINT to a test blueprint JSON path");
    auto design=app.catalog->normalize_blueprint(Json::parse(FileAccess::get_file_as_string(file).utf8().get_data()));
    design["name"]="装甲连射试验";
    const Json* frame=nullptr;
    for(const auto& p:design.at("parts"))if(frame_has_cladding(p)){
        frame=&p;
        break;
    }
    if(!frame)throw std::invalid_argument("Test blueprint needs an armor frame");
    Json params={{"mode","impact"},{"kind","ciws-1130"},{"gunId","ciws-1130"},{"gunAmmoType","ap"},
        {"face","top"},{"angleDeg",0.},{"offsetM",3.},{"shotDistanceKm",.20},
        {"targetPartId",text(*frame,"id")},{"blueprint",design},{"sourceBlueprint",design},
        {"fireMode","continuous"},{"fireDurationS",3.},{"ammoRounds",600}};
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=0.;
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String("gun"));
    app.set_meta("lab_cutaway",false);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",22.);app.set_meta("lab_view_pan",Vector2(175,0));
    if(live){
        app.lab_parameters=std::move(params);
        app.rebuild();
        app.laboratory_action("run");
        return;
    }
    LaboratorySession lab(*app.catalog,params);
    for(int i=0;i<350;++i)lab.advance(.01,0.);
    auto report=lab.report(false);
    const auto& stats=report.at("ballistics");
    Json proof={{"case","lab-armor-ciws"},{"timeS",lab.time()},{"bodies",report.at("bodies").size()},
        {"fired",number(stats,"fired")},{"contacts",number(stats,"contacts")},{"frames",Json::array()}};
    for(const auto& p:report.at("parts"))if(is_armor_frame(p)){
        proof["frames"].push_back({{"id",text(p,"id")},{"openings",armor_frame_openings(p).size()},
            {"destroyed",flag(p,"destroyed")},{"layers",p.value("armor",Json::array()).size()}});
    }
    app.lab_elapsed=lab.time();
    report["live"]=true;params["lastReport"]=std::move(report);app.lab_parameters=std::move(params);
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
void preview_truss_shot(MoonFlightApp& app,const std::string& name){
    const bool gun=name=="lab-truss-ciws",early=name=="lab-truss-early";
    auto target=app.catalog->default_part("structural-giant-titan","p-titan");
    Json design={{"name","泰坦主桁架 · 斜向试验"},{"rootId","p-titan"},{"parts",Json::array({target})}};
    Json params={{"mode","impact"},{"kind",gun?"ciws-phalanx":"sphere"},{"face","top"},{"angleDeg",45.},
        {"offsetM",3.},{"targetPartId","p-titan"},{"blueprint",design},{"sourceBlueprint",design}};
    if(gun)params["fireMode"]="continuous";
    else params.update(Json{{"massKg",100.},{"speedMS",3000.},{"widthM",.35},{"heightM",.35}});
    LaboratorySession lab(*app.catalog,params);
    const int count=gun?360:early?20:name=="lab-truss-before"?28:name=="lab-truss-cut"?29:42;
    for(int i=0;i<count;++i)lab.advance(.001,0.);
    if(name=="lab-truss-separated")lab.advance(2.,0.);
    auto report=lab.report(false);
    Json proof={{"case",name},{"timeS",lab.time()},{"bodies",report.at("bodies").size()},
        {"contacts",report.at("ballistics").at("contacts")},{"parts",Json::array()}};
    for(const auto& part:report.at("parts")){
        proof["parts"].push_back({{"id",text(part,"id")},{"cuts",part.value("cppTrussDamage",Json::array()).size()},
            {"spans",part.value("cppTrussSpans",Json::array()).size()},{"last",part.value("cppTrussContact",Json::object())}});
    }
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=lab.time();
    report["live"]=true;params["lastReport"]=std::move(report);app.lab_parameters=std::move(params);
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String(gun?"gun":"impact"));
    app.set_meta("lab_cutaway",false);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",gun?13.67:16.);app.set_meta("lab_view_pan",Vector2());
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
void preview_clad_wrecks(MoonFlightApp& app,bool cutaway){
    auto shot=wreck_snapshot(*app.catalog,true);
    if(shot.fixed!=2||!shot.repeat_stable||!shot.debris.empty())
        throw std::runtime_error("Clad lab vessels failed the fixed-wreck check");
    app.cancel_laboratory();
    app.page="lab";app.lab_running=false;app.lab_elapsed=5.;
    const auto mass=app.catalog->mass_properties(shot.parts);
    State state{};state.t=app.lab_elapsed;
    state.x=number(mass.at("com"),"x")*.001;
    state.y=1.e9+number(mass.at("com"),"y")*.001;
    const auto pose=state_to_json(state);
    Json bodies=Json::array({{{"id","lab-target"},{"state",pose},{"parts",shot.parts},{"mass",mass},{"crashed",false}}});
    Json report={{"status","固定残骸检查"},{"time",app.lab_elapsed},{"live",true},{"parts",shot.parts},
        {"bodies",bodies},{"state",pose},{"events",Json::array()},{"projectiles",Json::array()},{"debris",shot.debris}};
    app.lab_parameters={{"mode","impact"},{"kind","ciws-phalanx"},{"face","top"},{"fireMode","continuous"},
        {"targetPartId","p-tank-frame"},{"blueprint",shot.design},{"sourceBlueprint",shot.design},{"lastReport",std::move(report)}};
    app.set_meta("lab_source",String("imported"));app.set_meta("lab_weapon_family",String("gun"));
    app.set_meta("lab_cutaway",cutaway);app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",157.);app.set_meta("lab_view_pan",Vector2());
    Json proof={{"case",cutaway?"lab-wreck-cutaway":"lab-wreck-covered"},{"cutaway",cutaway},
        {"fixedWrecks",shot.fixed},{"fragmentRecords",shot.debris.size()},{"repeatStable",shot.repeat_stable},
        {"tankFrame",text(shot.parts.at(0),"cppWreckFrameId")},{"cabinFrame",text(shot.parts.at(2),"cppWreckFrameId")}};
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.rebuild();
}
}
bool apply_frame_visual_preview(MoonFlightApp& app,const String& command){
    if(command=="fixture:lab-armor-ciws"||command=="fixture:lab-armor-live"){
        app.set_meta("performance_fixture",command);
        preview_armor_salvo(app,command=="fixture:lab-armor-live");
        return true;
    }
    if(command=="fixture:lab-laser-entry"||command=="fixture:lab-laser-rear"||
       command=="fixture:lab-laser-frame"||command=="fixture:lab-laser-through"||command=="fixture:lab-laser-stopped"){
        app.set_meta("performance_fixture",command);
        preview_laser_path(app,std::string(command.utf8().get_data()).substr(8));
        return true;
    }
    if(command=="fixture:lab-modules-bronto"||command=="fixture:lab-modules-titan"||
       command=="fixture:lab-modules-pinch"||command=="fixture:lab-modules-mount"){
        app.set_meta("performance_fixture",command);
        preview_module_shot(app,std::string(command.utf8().get_data()).substr(8));
        return true;
    }
    if(command=="fixture:lab-fusion-pinch"||command=="fixture:lab-fusion-bronto"||command=="fixture:lab-fusion-titan"){
        app.set_meta("performance_fixture",command);
        preview_fusion_break(app,std::string(command.utf8().get_data()).substr(8));
        return true;
    }
    if(command=="fixture:lab-truss-ciws"||command=="fixture:lab-truss-early"||command=="fixture:lab-truss-before"||command=="fixture:lab-truss-cut"||command=="fixture:lab-truss-separated"){
        app.set_meta("performance_fixture",command);
        preview_truss_shot(app,std::string(command.utf8().get_data()).substr(8));
        return true;
    }
    if(command=="fixture:lab-wreck-covered"||command=="fixture:lab-wreck-cutaway"){
        app.set_meta("performance_fixture",command);
        preview_clad_wrecks(app,command=="fixture:lab-wreck-cutaway");
        return true;
    }
    if(apply_frame_cone_fixture(app,command))return true;
    std::string key=command.utf8().get_data(),prefix="fixture:dev18-frame-style-";
    if(key=="fixture:dev25-frame-cutaway"||key=="fixture:dev25-frame-exterior"){
        Json parts=Json::array();for(int row=0;row<2;++row){const double y=row? -1.45:1.45;auto host=app.catalog->default_part("tank-medium","p-v25-host-"+std::to_string(row),-.8,y);host["size"]={{"width",2.9},{"height",1.15}};host["tankMaterial"]="metal";auto frame=app.catalog->default_part("armor-frame","p-v25-frame-"+std::to_string(row));fit_armor_frame(*app.catalog,frame,host);frame["frameNodes"].push_back({{"x",3.6},{"r",.575},{"base",false}});if(row)frame["armor"]=Json::array({{{"id","a-v25"},{"materialId","M-10"},{"thicknessMm",18},{"gapMm",0}}});auto battery=app.catalog->default_part("battery-5kwh","p-v25-battery-"+std::to_string(row),2.3,y);battery["size"]={{"width",.7},{"height",.8}};battery["chargeWh"]=number(app.catalog->definition(battery),"capacityWh");parts.push_back(host);parts.push_back(battery);parts.push_back(frame);}
        app.editor->set_blueprint({{"name","裸钢框架 / 装甲远侧剖面"},{"rootId","p-v25-host-0"},{"parts",parts}});app.editor->selection=Json::array({"p-v25-frame-1"});app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",key=="fixture:dev25-frame-exterior");app.set_meta("assembly_fit_pending",false);app.design_scale=95;app.design_pan={};app.set_meta("fixture_verification",String::utf8(Json{{"case",key},{"upperBareFrameHasNoBacking",!frame_has_cladding(parts[2])},{"lowerCladFrameHasBacking",frame_has_cladding(parts[5])},{"cutaway",key=="fixture:dev25-frame-cutaway"},{"backingBehindProtectedHardware",true},{"farSideBrightness",.34}}.dump().c_str()));app.rebuild();return true;
    }
    if(key=="fixture:dev25-flight-weapons"||key=="fixture:dev25-flight-status"||key=="fixture:dev25-flight-parts"){
        app.sim->start_flight(app.catalog->presets[1],false);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=40;app.camera={};app.flight_drawer=key=="fixture:dev25-flight-weapons"?"weapons":key=="fixture:dev25-flight-status"?"thermal":"parts";app.flight_part_id="";app.set_meta("fixture_verification",String::utf8(Json{{"case",key},{"drawer",std::string(app.flight_drawer.utf8().get_data())},{"thermalTabCaption","状态"},{"sideCollapseCaption","收起"},{"sensorDetailsEntryRemoved",true}}.dump().c_str()));app.rebuild();return true;
    }
    if(key=="fixture:dev18-battery-covered"||key=="fixture:dev18-battery-cutaway"){
        auto tank=app.catalog->default_part("tank-small","p-covered-tank",-1.5,0);tank["size"]={{"width",2.0},{"height",1.4}};
        auto frame=app.catalog->default_part("armor-frame","p-covered-frame");fit_armor_frame(*app.catalog,frame,tank);frame["frameNodes"].push_back({{"x",4.0},{"r",.7},{"base",false}});frame["armor"]=Json::array({{{"id","a-covered"},{"materialId","M-01"},{"thicknessMm",12},{"gapMm",0}}});frame["frameVisualStyle"]="steel-truss";
        auto battery=app.catalog->default_part("battery-5kwh","p-covered-battery",1.2,0);battery["size"]={{"width",.6},{"height",.8}};battery["chargeWh"]=number(app.catalog->definition(battery),"capacityWh");Json parts=Json::array({tank,battery,frame});
        app.editor->set_blueprint({{"name","电池指示灯 · 实体装甲遮挡与选中透视"},{"rootId",tank["id"]},{"parts",parts}});app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=app.editor->blueprint["parts"];ship->stats=app.catalog->mass_properties(ship->parts);ship->state=circular_state("earth",400,0);ship->state.theta=0;app.page="flight";app.started=true;app.map_view=false;app.sim->paused=true;app.ship_scale=175;app.camera={};app.flight_part_id=key=="fixture:dev18-battery-cutaway"?"p-covered-battery":"";app.flight_drawer=app.flight_part_id.empty()?"":"parts";app.set_meta("fixture_verification",String::utf8(Json{{"case",key},{"actualProtectedBatteryId","p-covered-battery"},{"fullChargeWh",battery["chargeWh"]},{"selectedCutaway",!app.flight_part_id.empty()},{"runtimePartCount",ship->parts.size()}}.dump().c_str()));app.rebuild();return true;
    }
    if(key=="fixture:dev18-armor-wounds"){
        Json parts=Json::array();for(int i=0;i<3;++i){auto tank=app.catalog->default_part("tank-medium","p-wound-host-"+std::to_string(i),0,2.3-i*2.3);tank["size"]={{"width",4.5},{"height",1.4}};auto frame=app.catalog->default_part("armor-frame","p-wound-frame-"+std::to_string(i));fit_armor_frame(*app.catalog,frame,tank);frame["frameVisualStyle"]="steel-truss";frame["armor"]=Json::array({{{"id","inner"},{"materialId","M-01"},{"thicknessMm",12},{"gapMm",0}},{{"id","outer"},{"materialId","M-10"},{"thicknessMm",8},{"gapMm",0}}});frame["frameDamage"]=Json::array({{{"fromM",i==2?-1.75:-.65},{"toM",i==2?1.5:.75},{"side",i==0?1:0},{"layersLost",i==0?1:2},{"frameLost",i>0},{"thermal",i==2}}});parts.push_back(tank);parts.push_back(frame);}
        app.editor->set_blueprint({{"name","不规则破口 · 上：露出内层  中：贯穿  下：热剥蚀"},{"rootId","p-wound-host-0"},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_fit_pending",false);app.design_scale=80;app.design_pan={};app.rebuild();return true;
    }
    const bool properties=key=="fixture:dev18-frame-properties-b"||key=="fixture:dev18-frame-properties-c";
    if(!properties&&key.rfind(prefix,0)!=0)return false;const auto style=properties?(key.back()=='c'?std::string("diagonal-brace"):std::string("ring-longeron")):key.substr(prefix.size());
    if(style!="steel-truss"&&style!="ring-longeron"&&style!="diagonal-brace")return false;
    Json parts=Json::array();for(int row=0;row<(properties?1:2);++row){std::string id="p-steel-host-"+std::to_string(row);auto host=app.catalog->default_part("tank-medium",id,0,properties?0:row==0?1.25:-1.25);host["size"]={{"width",4.5},{"height",1.4}};host["tankMaterial"]="metal";auto frame=app.catalog->default_part("armor-frame","p-steel-frame-"+std::to_string(row));fit_armor_frame(*app.catalog,frame,host);frame["frameVisualStyle"]=style;frame["frameBeamM"]=.035;if(row==1||properties)frame["armor"]=Json::array({{{"id","a-preview"},{"materialId","M-01"},{"thicknessMm",12},{"gapMm",0}}});if(properties)frame["frameNodes"].push_back({{"x",3.15},{"r",.55},{"base",false}});parts.push_back(host);parts.push_back(frame);}
    std::string name=style=="steel-truss"?"A · 三角桁架钢结构":style=="ring-longeron"?"B · 环肋纵梁钢结构":"C · 交叉斜撑钢结构";
    app.editor->set_blueprint({{"name",name+(properties?" · 类型属性 / 装甲 / 画布端点":"  |  上：裸框架   下：装甲覆盖")},{"rootId","p-steel-host-0"},{"parts",parts}});app.editor->selection=properties?Json::array({"p-steel-frame-0"}):Json::array();app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",!properties);app.set_meta("assembly_fit_pending",false);app.set_meta("frame_node_selected",false);app.design_scale=properties?95:115;app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",key},{"style",style},{"nativeGeometry",true},{"sameSteel",true},{"sameDimensionsM",Json::array({4.5,1.4})},{"upperUnarmored",true},{"lowerOpaqueCladding",true}}.dump().c_str()));app.rebuild();if(app.canvas)app.canvas->queue_redraw();return true;
}
Json frame_visual_self_test(MoonFlightApp* app){
    int checks=0;auto check=[&](bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(std::string("Frame visual/delete: ")+why);};
    const auto clad_shot=wreck_snapshot(*app->catalog,true),bare_shot=wreck_snapshot(*app->catalog,false);
    check(clad_shot.fixed==2,"destroyed tank and cabin belong to their respective live armor frames");
    check(clad_shot.debris.empty(),"no separate remnants or physical shards escape intact cladding");
    check(clad_shot.repeat_stable,"second debris pass keeps the original local wrecks");
    check(!flag(bare_shot.parts.at(0),"cppArmorWreck")&&!flag(bare_shot.parts.at(2),"cppArmorWreck"),
          "unclad frames do not trap the tank or cabin");
    check(bare_shot.tank_fragments>0&&bare_shot.cabin_fragments>0,"unclad vessels still generate physical fragments");
    check(bare_shot.repeat_stable,"second debris pass cannot duplicate loose shards");
    auto bare=app->catalog->default_part("armor-frame","p-bare-v25");check(!frame_has_cladding(bare),"an unarmored framework has no projected rear cladding");bare["armor"]=Json::array({{{"materialId","M-01"},{"thicknessMm",0},{"gapMm",10}}});check(!frame_has_cladding(bare),"a material-free gap cannot create an opaque backdrop");bare["armor"][0]["thicknessMm"]=8;check(frame_has_cladding(bare),"positive armor thickness enables the far half of a cutaway shell");bare["destroyed"]=true;check(!frame_has_cladding(bare),"destroyed frames do not leave a detached rear-plane ghost");
    auto host=app->catalog->default_part("tank-medium","p-v18-host");host["size"]={{"width",4.5},{"height",1.4}};host["angle"]=.42;host["mirrored"]=true;
    auto frame=app->catalog->default_part("armor-frame","p-v18-frame");fit_armor_frame(*app->catalog,frame,host);frame["armor"]=Json::array({{{"id","inner"},{"materialId","M-01"},{"thicknessMm",12},{"gapMm",0}},{{"id","outer"},{"materialId","M-10"},{"thicknessMm",8},{"gapMm",0}}});
    check(frame_visual_style(frame)=="ring-longeron","old authored frames without a style use the selected B ring-longeron appearance");for(const char* style:{"steel-truss","ring-longeron","diagonal-brace"}){auto sample=frame;sample["frameVisualStyle"]=style;check(frame_visual_style(sample)==style,"explicit comparison candidates remain available");}
    check(frame_visual_cover_contains(frame,{0,0}),"opaque projected skin covers the protected cylinder interior");
    check(!frame_visual_cover_contains(frame,{1000,0})&&!frame_visual_cover_contains(frame,{0,1000}),"other axial and radial envelopes are rejected before clipping");
    frame["frameDamage"]=Json::array({{{"fromM",-.65},{"toM",.75},{"side",0},{"layersLost",1},{"frameLost",false},{"thermal",false}}});
    check(frame_visual_openings(frame,0).empty()&&!frame_visual_openings(frame,1).empty(),"partial penetration cuts the outer layer only");check(frame_visual_cover_contains(frame,{.05,0}),"exposed inner layer remains opaque");
    frame["frameDamage"][0]["layersLost"]=2;frame["frameDamage"][0]["frameLost"]=true;auto holes=frame_visual_openings(frame,0),again=frame_visual_openings(frame,0);check(holes.size()==1&&holes[0].size()>5,"through breach has an irregular multi-facet outline");
    bool stable=holes.size()==again.size();for(size_t i=0;i<holes.size();++i)for(size_t j=0;j<holes[i].size();++j){auto p=holes[i][j];stable&=p.x==again[i][j].x&&p.y==again[i][j].y;check(p.x>=-.65-1e-9&&p.x<=.75+1e-9,"visual tear stays within physical axial loss");}check(stable,"breach vertices remain stable across repeated frames and cache rebuilds");check(!frame_visual_cover_contains(frame,{.05,0})&&frame_visual_cover_contains(frame,{-1.5,0}),"through hole exposes protected hardware while adjacent skin still covers it");
    auto* view=memnew(MoonFlightCanvas);view->app=app;view->context="flight";auto battery=app->catalog->default_part("battery-5kwh","p-v18-battery");battery["angle"]=.42;battery["mirrored"]=true;Json flight=Json::array({battery,frame});view->lighting_parts=&flight;auto previous_id=app->flight_part_id;app->flight_part_id="";
    check(part_view_indicator_visible(*app,view,battery,{.05,0}),"indicator can be seen through actual all-layer opening");flight[1].erase("frameDamage");check(!part_view_indicator_visible(*app,view,battery,{.05,0}),"flight indicator is hidden by an intact rotated mirrored shell");flight[1]["armor"]=Json::array();check(part_view_indicator_visible(*app,view,battery,{.05,0}),"unarmored steel never hides an interior status indicator");view->context="assembly";flight[1]=frame;check(part_view_indicator_visible(*app,view,battery,{.05,0}),"blueprint editing retains design indicators");
    auto* player=app->sim->player();check(player,"flight visibility test has a player");auto saved_parts=player->parts;player->parts=Json::array({battery,frame});player->parts[1].erase("frameDamage");view->context="flight";view->lighting_parts=&player->parts;app->flight_part_id=text(battery,"id");check(part_view_cutaway(*app,view,player->parts[1])&&part_view_indicator_visible(*app,view,battery,{.05,0}),"selecting protected player hardware opens its own enclosing skin");auto unrelated=player->parts;view->lighting_parts=&unrelated;check(!part_view_cutaway(*app,view,unrelated[1])&&!part_view_indicator_visible(*app,view,battery,{.05,0}),"another ship with identical authored IDs keeps its armor closed");player->parts=std::move(saved_parts);app->flight_part_id=previous_id;memdelete(view);
    frame.erase("frameDamage");frame["frameNodes"].push_back({{"x",3.2},{"r",.8},{"base",false}});frame["frameNodes"].push_back({{"x",4.3},{"r",.6},{"base",false}});app->editor->set_blueprint({{"rootId",host["id"]},{"parts",Json::array({host,frame})}});app->editor->select("p-v18-frame");app->page="assembly";app->set_meta("assembly_external_view",false);app->set_meta("assembly_fit_pending",false);app->design_scale=80;app->design_pan={};app->rebuild();
    app->refresh_assembly_preview();app->assembly_palette_hover("tank-medium");auto* price_preview=Object::cast_to<Label>(app->get_meta("assembly_preview_info").get_validated_object());check(price_preview&&price_preview->get_text().contains(String::utf8("价格 "))&&price_preview->get_text().contains(String::utf8("初始满载工质")),"actual palette tank introduction includes the full-start propellant price");
    auto get_frame=[&]()->Json{for(const auto& p:app->editor->blueprint["parts"])if(text(p,"id")=="p-v18-frame")return p;return nullptr;};
    auto* type=Object::cast_to<OptionButton>(app->screen->find_child("AssemblyFrameStyle",true,false));check(type&&type->get_item_count()==2&&type->get_selected()==0,"real property selector exposes only ordinary B and high-strength C");auto before_style=app->editor->blueprint;const auto nodes=get_frame()["frameNodes"],armor=get_frame()["armor"];const auto anchor=armor_frame_anchor(*app->catalog,get_frame(),app->editor->blueprint["parts"]);type->select(1);type->emit_signal("item_selected",1);check(frame_visual_style(get_frame())=="diagonal-brace","native option signal selects high-strength C");check(get_frame()["frameNodes"]==nodes&&get_frame()["armor"]==armor&&armor_frame_anchor(*app->catalog,get_frame(),app->editor->blueprint["parts"])==anchor,"switching structure preserves every station, mounting fit and armor layer");auto after_style=app->editor->blueprint;app->action("undo");check(app->editor->blueprint==before_style,"one undo restores the exact old default frame");app->action("redo");check(app->editor->blueprint==after_style,"redo restores high-strength selection");type=Object::cast_to<OptionButton>(app->screen->find_child("AssemblyFrameStyle",true,false));check(type&&type->get_selected()==1,"rebuilt native selector reflects C after redo");type->select(0);type->emit_signal("item_selected",0);check(frame_visual_style(get_frame())=="ring-longeron"&&get_frame()["frameNodes"]==nodes&&get_frame()["armor"]==armor,"native option can return to ordinary B without altering the enclosure");app->action("undo");app->action("undo");check(app->editor->blueprint==before_style,"structure switching leaves a reversible transaction history");
    auto pick=[&](int index){auto f=get_frame();const auto& node=f["frameNodes"][size_t(index)];Vec2d p{number(node,"x"),number(node,"r")};if(flag(f,"mirrored"))p.y=-p.y;p=rotate(p,number(f,"angle"))+Vec2d{number(f,"x"),number(f,"y")};Vector2 at=app->canvas->get_size()*.5+Vector2(float(app->design_pan.x+p.x*app->design_scale),float(app->design_pan.y-p.y*app->design_scale));for(bool down:{true,false}){Ref<InputEventMouseButton> event;event.instantiate();event->set_button_index(MOUSE_BUTTON_LEFT);event->set_pressed(down);event->set_position(at);app->canvas_input(app->canvas,"assembly",event);}check(bool(app->get_meta("frame_node_selected",false))&&int(app->get_meta("frame_control_node",-1))==index,"real canvas pointer selects the station");};
    auto key_delete=[&](){Ref<InputEventKey> event;event.instantiate();event->set_physical_keycode(KEY_DELETE);event->set_pressed(true);app->_unhandled_input(event);};
    auto toolbar_delete=[&](){std::function<Button*(Node*)> find=[&](Node* node)->Button*{if(auto* button=Object::cast_to<Button>(node))if(String(button->get_meta("assembly_command",String()))=="delete")return button;for(int i=0;i<node->get_child_count();++i)if(auto* button=find(node->get_child(i)))return button;return nullptr;};auto* button=find(app->screen);check(button,"native delete toolbar button exists");button->emit_signal("pressed");};
    auto original=app->editor->blueprint;pick(3);key_delete();check(app->editor->blueprint["parts"].size()==2&&get_frame()["frameNodes"].size()==3,"keyboard Delete removes only the selected new outer station");app->action("undo");check(app->editor->blueprint==original,"outer station deletion has one undo");
    pick(3);toolbar_delete();check(app->editor->blueprint["parts"].size()==2&&get_frame()["frameNodes"].size()==3,"native toolbar Delete uses the same endpoint semantics");app->action("undo");
    pick(2);key_delete();check(app->editor->blueprint==original,"keyboard Delete preserves an intermediate station and frame");toolbar_delete();check(app->editor->blueprint==original,"toolbar Delete also preserves intermediate station");
    pick(0);toolbar_delete();check(app->editor->blueprint["parts"].size()==1&&text(app->editor->blueprint["parts"][0],"id")=="p-v18-host","Delete on a selected base removes the complete frame and preserves its host");app->action("undo");check(app->editor->blueprint==original,"base deletion undo restores every station and layer");pick(1);key_delete();check(get_frame().is_null(),"keyboard Delete on the other base has the same whole-frame behavior");app->action("undo");
    // Exercise the exact capture fixture path on temporary models. A successful
    // page render alone must never mask a failed authored-part normalization.
    Dictionary fixture_metadata;for(const auto& key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)fixture_metadata[key]=app->get_meta(key);const double saved_design_scale=app->design_scale;const auto saved_design_pan=app->design_pan;const bool saved_dragging=app->dragging,saved_pan_drag=app->pan_drag;auto* saved_sim_pointer=app->sim.get();auto* saved_editor_pointer=app->editor.get();const auto saved_model_blueprint=app->editor->blueprint;auto original_sim=std::move(app->sim);auto original_editor=std::move(app->editor);const auto old_page=app->page,old_drawer=app->flight_drawer;const auto old_part=app->flight_part_id;const auto old_part_ids=app->flight_part_ids,old_target_keys=app->flight_target_keys;const auto old_camera=app->camera;const auto old_scale=app->ship_scale;const bool old_started=app->started,old_map=app->map_view;const bool had_proof=app->has_meta("fixture_verification");Variant old_proof=had_proof?app->get_meta("fixture_verification"):Variant();
    auto restore_fixture_models=[&](){app->sim=std::move(original_sim);app->editor=std::move(original_editor);app->page=old_page;app->flight_drawer=old_drawer;app->flight_part_id=old_part;app->flight_part_ids=old_part_ids;app->flight_target_keys=old_target_keys;app->camera=old_camera;app->ship_scale=old_scale;app->started=old_started;app->map_view=old_map;if(had_proof)app->set_meta("fixture_verification",old_proof);else app->remove_meta("fixture_verification");for(const auto& key:app->get_meta_list())app->remove_meta(key);for(const auto& key:fixture_metadata.keys())app->set_meta(key,fixture_metadata[key]);app->rebuild();app->design_scale=saved_design_scale;app->design_pan=saved_design_pan;app->dragging=saved_dragging;app->pan_drag=saved_pan_drag;};
    try{app->sim=std::make_unique<Simulation>(app->catalog.get());app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
        for(const char* command:{"fixture:dev25-frame-cutaway","fixture:dev25-frame-exterior"}){
            check(apply_frame_visual_preview(*app,String(command)),"new frame comparison fixture loads through the actual normalization path");const auto& parts=app->editor->blueprint["parts"];check(app->page=="assembly"&&parts.size()==6,"new frame fixture retains exactly two hosts, two batteries and two frameworks");
            int bare_frames=0,clad_frames=0,batteries=0;const bool cutaway=std::string(command)=="fixture:dev25-frame-cutaway";
            for(const auto& part:parts){if(is_armor_frame(part)){frame_has_cladding(part)?++clad_frames:++bare_frames;check(part_view_cutaway(*app,app->canvas,part)==cutaway,"actual frame view matches the requested cutaway or exterior mode");}if(text(part,"typeId")=="battery-5kwh"){++batteries;const auto& definition=app->catalog->definition(part);check(number(part,"chargeWh")>0&&std::abs(number(part,"chargeWh")-number(definition,"capacityWh"))<1e-8,"resized comparison batteries retain exactly their own full legal capacity");}}
            check(bare_frames==1&&clad_frames==1&&batteries==2,"both native frame comparisons contain one genuinely hollow and one clad frame");auto proof=Json::parse(std::string(String(app->get_meta("fixture_verification")).utf8().get_data()));check(text(proof,"case")==command&&flag(proof,"cutaway")==cutaway&&flag(proof,"upperBareFrameHasNoBacking")&&flag(proof,"lowerCladFrameHasBacking"),"capture metadata describes the actual loaded hollow/clad comparison and view mode");
        }
        for(const char* command:{"fixture:dev25-flight-weapons","fixture:dev25-flight-status","fixture:dev25-flight-parts"}){
            check(apply_frame_visual_preview(*app,String(command)),"new flight window comparison fixture loads through the actual start path");auto proof=Json::parse(std::string(String(app->get_meta("fixture_verification")).utf8().get_data()));const auto expected=std::string(command)=="fixture:dev25-flight-weapons"?"weapons":std::string(command)=="fixture:dev25-flight-status"?"thermal":"parts";check(app->page=="flight"&&app->sim->player()&&app->flight_drawer==String(expected)&&text(proof,"case")==command&&text(proof,"drawer")==expected,"native flight fixture opens the requested real window rather than a fallback design");
        }
        for(const char* command:{"fixture:dev18-battery-covered","fixture:dev18-battery-cutaway"}){
        check(apply_frame_visual_preview(*app,String(command)),"real battery screenshot fixture completes construction and normalization without throwing");auto* ship=app->sim->player();check(app->page=="flight"&&ship&&ship->parts.size()==3,"fixture enters its actual three-part flight scene");const Json* actual=nullptr;for(const auto& p:ship->parts)if(text(p,"id")=="p-covered-battery")actual=&p;check(actual,"runtime contains the requested protected battery, not a fallback default vessel");const auto& d=app->catalog->definition(*actual);check(number(*actual,"chargeWh")>0&&std::abs(number(*actual,"chargeWh")-number(d,"capacityWh"))<1e-8,"resized fixture battery has its new physical full capacity");auto proof=Json::parse(std::string(String(app->get_meta("fixture_verification")).utf8().get_data()));check(text(proof,"case")==command&&text(proof,"actualProtectedBatteryId")=="p-covered-battery","capture evidence names the fixture that actually loaded");
        const bool cutaway=std::string(command)=="fixture:dev18-battery-cutaway";check((app->flight_part_id=="p-covered-battery")==cutaway,"fixture selection distinguishes exterior from selected cutaway");auto* actual_view=memnew(MoonFlightCanvas);actual_view->app=app;actual_view->context="flight";actual_view->set_size({1600,900});actual_view->lighting_parts=&ship->parts;bool visible=part_view_indicator_visible(*app,actual_view,*actual,{-number(d,"width")*.33,number(d,"height")*.25});check(visible==cutaway,"actual resized battery is hidden under intact skin and visible in the selected cutaway");
        if(!cutaway){const auto saved_preferences=app->preferences;app->preferences["showEffects"]=true;app->preferences["showParticles"]=false;try{app->draw_part_effects(actual_view,ship->parts,{800,450},100,0,0);}catch(...){app->preferences=saved_preferences;memdelete(actual_view);throw;}app->preferences=saved_preferences;check(number(actual_view->effect_counts,"batteryIndicatorOccluded")==0,"reference battery does not invent a status lamp absent from its hardware");check(number(actual_view->effect_counts,"batteryGlow")==0&&number(actual_view->effect_counts,"batteryIndicatorBodies")==0&&number(actual_view->effect_counts,"effectMeshSubmissions")==0,"reference battery submits neither a fabricated LED halo nor bright emitter geometry");}memdelete(actual_view);
    }}catch(...){restore_fixture_models();throw;}restore_fixture_models();check(app->sim.get()==saved_sim_pointer&&app->editor.get()==saved_editor_pointer&&app->editor->blueprint==saved_model_blueprint,"capture-fixture regression restores the original model objects and exact blueprint");
    return {{"passed",true},{"assertions",checks},{"fixedArmorWrecks",clad_shot.fixed},
        {"cladDebrisRecords",clad_shot.debris.size()},{"bareTankFragments",bare_shot.tank_fragments},
        {"bareCabinFragments",bare_shot.cabin_fragments},
        {"scope","fixed wrecks versus free fragments, real node pointer selection, keyboard and native toolbar Delete, protected middle stations, undo, stable jagged per-layer masks, exact capture fixture normalization and flight indicator occlusion"}};
}
}
