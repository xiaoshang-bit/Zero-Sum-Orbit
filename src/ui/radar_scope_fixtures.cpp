#include "radar_scope_fixtures.hpp"
#include "radar_scope.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_radar_scope_fixture(MoonFlightApp& app,const std::string& kind){
    const bool near=kind=="radar-scope-near",far=kind=="radar-scope-far",overview=kind=="radar-scope-overview",offline=kind=="radar-scope-offline",menu=kind=="radar-scope-menu";
    const bool stability=kind=="radar-scope-stability";
    if(!near&&!far&&!overview&&!offline&&!menu&&!stability)return false;
    app.cancel_laboratory();app.lab_running=false;reset_radar_scope_state(&app);
    auto cabin=app.catalog->default_part("crew-cabin","p-radar-fixture");
    Json blueprint={{"name","雷达观测显示验证"},{"rootId","p-radar-fixture"},{"parts",Json::array({cabin})}};
    app.editor->set_blueprint(blueprint);app.sim->reset(blueprint,false);app.sim->ships.resize(1);auto& own=*app.sim->player();
    own.parts.push_back(app.catalog->default_part("battery-5kwh","p-radar-battery",-3,0));own.parts.push_back(app.catalog->default_part("radar-search-small","p-radar-search",3,0));own.parts.push_back(app.catalog->default_part("radar-phased-panel","p-radar-track",5,0));own.stats=app.catalog->mass_properties(own.parts);
    app.sim->time=100.;own.state={0,1e6,0,0,.38,0,100.};own.hold_angle=.38;
    const double distance=far?125000.:1.2;const std::string primary="ship:scope-primary";
    auto contact=[&](std::string key,std::string name,Vec2d offset,bool enemy,bool locked,std::string type="ship"){
        State measured{own.state.x+offset.x,own.state.y+offset.y,0,0,0,0,100.};return Json{{"key",key},{"id",key.substr(key.find(':')+1)},{"name",name},{"kind",type},{"enemy",enemy},{"locked",locked},{"lockable",true},{"distanceKm",offset.length()},{"state",state_to_json(measured)},{"orbitReady",false},{"predictionWaitS",1.5}};
    };
    Json contacts=Json::array({contact(primary,"接触 01",{distance*.6,distance*.8},true,!overview),contact("ship:scope-friendly","友方 02",{-distance*.32,-distance*.16},false,false),contact("missile:scope-incoming","来袭 03",{-distance*.35,distance*.45},true,false,"missile"),contact("ship:scope-outside","远处 04",{overview?80.:distance*4,overview?20.:distance*3},true,false)});
    contacts[1]["friendly"]=true;
    auto passive=contact("ship:scope-passive","仅照射告警",{4e6,2e6},true,true);passive["passiveOnly"]=true;contacts.push_back(passive);
    auto stale=contact("ship:scope-stale","过期接触",{2e6,1e6},true,false);stale["state"]["t"]=80.;contacts.push_back(stale);
    auto invalid=contact("ship:scope-invalid","无效观测",{1,1},false,false);invalid["state"]["x"]="invalid";contacts.push_back(invalid);
    own.runtime["radarEnabled"]=true;own.runtime["communicationsEnabled"]=true;own.runtime["radarLockKey"]=overview?"":primary;
    own.runtime["radar"]={{"online",true},{"searchOnline",true},{"trackingOnline",true},{"rangeKm",5e6},{"searchRangeKm",5e6},{"trackingRangeKm",5e6},{"contacts",contacts},{"lockedCount",overview?0:1},{"illuminationWarnings",Json::array({{{"kind","radar-illumination"},{"enemy",true}}})}};
    app.sim->target_id=primary;const auto warm=radar_scope_frame(&app);if(!warm.online)throw std::runtime_error("Radar fixture cannot initialize its measured scope");
    if(offline){own.runtime["radarEnabled"]=false;own.runtime["radar"]["online"]=false;}
    const auto frame=radar_scope_frame(&app);const double expected=offline?0.:far?200000.:overview?100.:2.;
    if(frame.online==offline||std::abs(frame.range_km-expected)>1e-7*std::max(1.,expected))throw std::runtime_error("Radar fixture has wrong adaptive display range");
    if(!offline&&(frame.passive_count!=1||frame.stale_count!=1||frame.invalid_count!=1))throw std::runtime_error("Radar fixture exposes unmeasured or invalid positions");
    app.page="flight";app.started=true;app.map_view=false;app.flight_drawer="";app.flight_part_id.clear();app.ship_scale=50;app.camera={};app.sim->paused=true;app.paused_before_menu=true;
    app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;app.preferences["showPartBoxes"]=false;app.preferences["showShadows"]=false;
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"imposedObservations",true},{"notDetectionRangeTest",true},{"observerWorldPosition",{{"x",own.state.x},{"y",own.state.y}}},{"measuredTargetDistanceKm",distance},{"expectedDisplayRangeKm",expected},{"detectorRangeKm",5e6},{"targetExistsInTruthRegistry",false},{"offlineClearsPriorScope",offline},{"initialModel",radar_scope::diagnostics(frame)},{"scope","PPI presentation from supplied position observations; no sensor detection/range or target-truth claim"}}.dump().c_str()));
    app.rebuild();
    app.set_meta("radar_scope_fixture_menu",menu);
    app.set_meta("radar_scope_fixture_stability",stability);
    return true;
}
void tick_radar_scope_fixture(MoonFlightApp& app){
    if(bool(app.get_meta("radar_scope_fixture_stability",false))&&app.page=="flight"&&app.process_count>=12&&!app.resize_pending){
        auto* scope=Object::cast_to<Control>(app.get_meta("flight_radar_fixed_canvas").get_validated_object());
        auto* list=Object::cast_to<Control>(app.get_meta("flight_radar_contact_list").get_validated_object());
        if(!scope||!list||!list->get_child_count())return;
        auto* first=Object::cast_to<Button>(list->get_child(0));if(!first)return;
        if(!app.has_meta("radar_scope_test_before")){
            app.set_meta("radar_scope_test_before",scope->get_global_rect());
            app.set_meta("radar_scope_test_button",int64_t(first->get_instance_id()));
            app.set_meta("radar_scope_test_caption",first->get_text());
            app.set_meta("radar_scope_test_wait",int64_t(app.process_count)+4);
            auto& radar=app.sim->player()->runtime["radar"];
            radar["contacts"][0]["state"]["x"]=number(radar["contacts"][0]["state"],"x")+.3;
            for(auto& c:radar["contacts"])c["illuminating"]=false;
            radar["illuminationWarnings"]=Json::array();
            app.sim->target_id.clear();
            app.update_flight_hud();
        }else if(app.process_count>=int64_t(app.get_meta("radar_scope_test_wait"))){
            const auto before=Rect2(app.get_meta("radar_scope_test_before"));
            const auto after=scope->get_global_rect();
            const bool stable=before==after&&int64_t(first->get_instance_id())==int64_t(app.get_meta("radar_scope_test_button"));
            const bool updated=first->get_text()!=String(app.get_meta("radar_scope_test_caption"));
            if(!stable||!updated)throw std::runtime_error("Radar plot moved or contact control was replaced during a measured range and warning update");
            Json result=Json::parse(String(app.get_meta("fixture_verification")).utf8().get_data());
            result["plotRectStable"]=true;result["contactButtonRetained"]=true;result["contactDistanceUpdated"]=true;
            result["screenRect"]={{"x",after.position.x},{"y",after.position.y},{"width",after.size.x},{"height",after.size.y}};
            app.set_meta("fixture_verification",String::utf8(result.dump().c_str()));
            app.set_meta("radar_scope_fixture_stability",false);
        }
    }
    // Capture runner corrects the native client size after startup. That valid
    // resize rebuilds transient controls; exercise the real menu only after
    // layout settles, and allow its child controls to draw before readback.
    if(!app.has_meta("capture_ui_path")||!bool(app.get_meta("radar_scope_fixture_menu",false))||app.page!="flight"||app.process_count<20||app.resize_pending)return;
    if(!app.has_meta("sensor_radar_canvas"))return;
    auto* scope=Object::cast_to<MoonFlightCanvas>(app.get_meta("sensor_radar_canvas").get_validated_object());
    if(!scope||scope->get_size().x<=1||scope->get_size().y<=1)return;
    Control* menu=nullptr;if(app.has_meta("flight_contact_menu"))menu=Object::cast_to<Control>(app.get_meta("flight_contact_menu").get_validated_object());
    if(menu&&menu->is_visible_in_tree())return;
    const auto& frame=radar_scope_frame(&app);const auto bounds=radar_scope::layout({scope->get_size().x,scope->get_size().y});
    for(const auto& plot:frame.visible)if(plot.key=="ship:scope-primary"){
        const auto q=radar_scope::project(plot.offset_km,frame.range_km);Vector2 at=scope->get_global_position()+Vector2(float(bounds.center.x+q.x*bounds.radius),float(bounds.center.y+q.y*bounds.radius));
        app.show_contact_menu(String("ship:scope-primary"),at,scope);app.update_contact_menu();app.set_meta("capture_ui_min_frame",app.process_count+3);return;
    }
    throw std::runtime_error("Radar menu fixture lost its measured target");
}
}
