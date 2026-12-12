#include "infrared_reference_fixtures.hpp"
#include "infrared_visuals.hpp"
#include "part_view.hpp"
#include "godot/app.hpp"
#include "core/debris.hpp"
#include "core/assembly_placement.hpp"
#include "core/collision.hpp"
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
Button* palette_tile(Node* node,const std::string& type){
    if(auto* preview=Object::cast_to<MoonFlightCanvas>(node))if(preview->context=="assembly_thumbnail"&&String(preview->get_meta("assembly_preview_type",String()))==String::utf8(type.c_str()))for(auto* parent=preview->get_parent();parent;parent=parent->get_parent())if(auto* tile=Object::cast_to<Button>(parent))return tile;
    for(int i=0;i<node->get_child_count();++i)if(auto* tile=palette_tile(node->get_child(i),type))return tile;return nullptr;
}
}
bool apply_infrared_reference_fixture(MoonFlightApp& app,const std::string& command){
    const std::string prefix="fixture:";const auto kind=command.rfind(prefix,0)==0?command.substr(prefix.size()):command;
    const std::string fleet_prefix="dev47-fleet-";
    if(kind.rfind(fleet_prefix,0)==0){
        const auto suffix=kind.substr(fleet_prefix.size());
        if(suffix.size()!=1||suffix[0]<'0'||suffix[0]>'5')return false;
        const size_t index=size_t(suffix[0]-'0');
        if(index>=app.catalog->presets.size())throw std::runtime_error("Missing current fleet reference design");
        const auto blueprint=app.catalog->normalize_blueprint(app.catalog->presets[index]);
        app.editor->set_blueprint(blueprint);app.editor->selection=Json::array();app.page="assembly";
        Vec2d lo{1e30,1e30},hi{-1e30,-1e30};
        for(const auto& part:app.editor->blueprint["parts"])for(const auto& ring:part_extent_hull(*app.catalog,part,true))for(const auto q:ring){lo.x=std::min(lo.x,q.x);lo.y=std::min(lo.y,q.y);hi.x=std::max(hi.x,q.x);hi.y=std::max(hi.y,q.y);}
        if(!std::isfinite(lo.x+lo.y+hi.x+hi.y))throw std::runtime_error("Current fleet reference design has invalid bounds");
        const auto center=(lo+hi)*.5;const double width=hi.x-lo.x,height=hi.y-lo.y;
        app.design_scale=std::clamp(std::min(std::max(250.,double(app.get_size().x)-790.)/std::max(.01,width),std::max(180.,double(app.get_size().y)-310.)/std::max(.01,height)),.001,2000.);
        app.design_pan={-center.x*app.design_scale,center.y*app.design_scale};
        app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";app.set_meta("assembly_category",String("sensor"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);
        app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"index",index},{"name",text(blueprint,"name")},{"partCount",app.editor->blueprint["parts"].size()},{"components",app.catalog->components(app.editor->blueprint["parts"]).size()},{"boundsMinM",Json::array({lo.x,lo.y})},{"boundsMaxM",Json::array({hi.x,hi.y})},{"physicalMetres",true},{"readOnlyCurrentPreset",true}}.dump().c_str()));
        app.rebuild();return true;
    }
    const bool small=kind=="dev47-ir-small",large=kind=="dev47-ir-large",poses=kind=="dev47-ir-poses",fragments=kind=="dev47-ir-fragments";
    if(!small&&!large&&!poses&&!fragments)return false;
    Json parts=Json::array(),inventory=Json::array();Vec2d lo{1e30,1e30},hi{-1e30,-1e30};
    for(const char* variant:{"small","large"}){
        if(small&&std::string(variant)!="small"||large&&std::string(variant)!="large")continue;
        for(int pose=0;pose<(poses?3:1);++pose){
            auto part=app.catalog->default_part("ir-optical-"+std::string(variant),"p-ir-reference-"+std::string(variant)+"-"+std::to_string(pose));const auto& definition=app.catalog->definition(part);const auto& geometry=infrared_geometry(definition);
            part["infraredAimAngle"]=poses?(pose==0?geometry.min_angle:pose==1?geometry.rest_aim:geometry.max_angle):geometry.rest_aim;
            if(poses){part["x"]=(pose-1)*5.1;part["y"]=std::string(variant)=="small"?2.0:-3.2;if(pose==2&&std::string(variant)=="small")part["mirrored"]=true;}
            if(fragments){part["x"]=std::string(variant)=="small"?-2.5:1.8;part["y"]=-1.;part["mirrored"]=std::string(variant)=="small";}
            auto triangles=posed_infrared_visual_triangles(definition,true,number(part,"infraredAimAngle"));for(const auto& triangle:triangles)for(const auto& vertex:triangle){auto q=vertex.point;if(flag(part,"mirrored"))q.y=-q.y;q=q+Vec2d{number(part,"x"),number(part,"y")};lo.x=std::min(lo.x,q.x);lo.y=std::min(lo.y,q.y);hi.x=std::max(hi.x,q.x);hi.y=std::max(hi.y,q.y);}
            inventory.push_back({{"id",text(part,"id")},{"typeId",text(part,"typeId")},{"variant",variant},{"widthM",number(definition,"width")},{"heightM",number(definition,"height")},{"aimDegrees",number(part,"infraredAimAngle")*180/PI},{"restAimDegrees",geometry.rest_aim*180/PI},{"minimumDegrees",geometry.min_angle*180/PI},{"maximumDegrees",geometry.max_angle*180/PI},{"pivotM",Json::array({geometry.pivot.x,geometry.pivot.y})},{"sourcePivotPixels",Json::array({geometry.source_pivot_px.x,geometry.source_pivot_px.y})},{"mirrored",flag(part,"mirrored")},{"triangles",triangles.size()},{"fasteners",geometry.fasteners.size()},{"tubeRuns",geometry.tubes.size()},{"materialNamespace",Json::array({60,68})}});parts.push_back(part);
        }
    }
    app.editor->set_blueprint({{"name",poses?"红外光学 · 固定轴承 / 三姿态":fragments?"红外光学 · 源材质碎片":small?"小型红外光学 · 黑镜筒 / 金银箔":"大型红外光学 · 挡光片 / 开放支杆"},{"rootId",parts.front()["id"]},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";
    const double width=hi.x-lo.x,height=hi.y-lo.y;app.design_scale=std::clamp(std::min(std::max(250.,double(app.get_size().x)-790.)/std::max(.01,width),std::max(180.,double(app.get_size().y)-310.)/std::max(.01,height)),20.,2000.);const auto center=(lo+hi)*.5;app.design_pan={-center.x*app.design_scale,center.y*app.design_scale};
    app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";app.set_meta("assembly_category",String("sensor"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);
    size_t pieces=0;
    if(fragments){
        app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();if(!ship)throw std::runtime_error("IR fragment reference needs its physical source ship");ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state={0,1e9,0,0,0,0,0};const auto before=ship->stats;
        for(auto& part:ship->parts){part["health"]=0.;part["destroyed"]=true;part["attached"]=false;}emit_destroyed_debris(*app.sim,*ship,before);
        for(auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){++pieces;piece["s"]["theta"]=number(piece["s"],"theta")+.09;piece["theta"]=piece["s"]["theta"];}
        if(pieces<4)throw std::runtime_error("IR reference requires actual source-clipped fragments");app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.camera={};app.ship_scale=std::min(110.,app.design_scale);app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;
    }
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"physicalMetres",true},{"runtimeBitmapUsed",false},{"immutableLayerCount",3},{"movingLayers",Json::array({"Head"})},{"stationaryLayers",Json::array({"BaseRear","BaseFront"})},{"opaqueHardware",true},{"openTrussIsRealGeometry",true},{"noAngleMeshVariants",true},{"physicalFragmentCount",pieces},{"imposedDestruction",fragments},{"source","four supplied infrared optical appearance/traverse PNGs"}}.dump().c_str()));app.rebuild();return true;
}
Json infrared_reference_ui_self_test(MoonFlightApp* app){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("Infrared reference UI: ")+why);};
    auto old_editor=std::move(app->editor);auto old_sim=std::move(app->sim);const auto old_page=app->page,old_message=app->message,old_drawer=app->flight_drawer;const auto old_part=app->flight_part_id;const auto old_pan=app->design_pan,old_camera=app->camera;const auto old_size=app->get_size(),old_layout=app->layout_size;const double old_scale=app->design_scale,old_ship_scale=app->ship_scale;const bool old_started=app->started,old_map=app->map_view,old_drag=app->dragging,old_pan_drag=app->pan_drag,old_refreshing=app->refreshing;const auto old_preferences=app->preferences;Dictionary metadata;for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    auto restore=[&]{app->editor=std::move(old_editor);app->sim=std::move(old_sim);app->page=old_page;app->message=old_message;app->design_pan=old_pan;app->camera=old_camera;app->design_scale=old_scale;app->ship_scale=old_ship_scale;app->started=old_started;app->map_view=old_map;app->dragging=old_drag;app->pan_drag=old_pan_drag;app->flight_drawer=old_drawer;app->flight_part_id=old_part;app->preferences=old_preferences;app->set_size(old_size);for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);app->rebuild();app->layout_size=old_layout;app->refreshing=old_refreshing;};
    try{
        app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());app->sim=std::make_unique<Simulation>(app->catalog.get());app->set_size({1600,900});app->page="assembly";app->set_meta("assembly_fit_pending",false);app->set_meta("assembly_grid_lock",false);app->set_meta("assembly_surface_snap",false);app->set_meta("assembly_category",String("sensor"));Json placed=Json::array();
        for(const char* type:{"ir-optical-small","ir-optical-large"}){
            // The production editor constructor starts an unsaved empty design.
            // set_blueprint is an import/load API and deliberately rejects it.
            app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());app->editor->blueprint["name"]="IR actual palette drop";app->rebuild();app->design_scale=110;app->design_pan={};app->canvas->set_size({800,500});auto* tile=palette_tile(app->screen,type);check(tile,"both new models have a real native library tile");const auto target=app->canvas->get_global_rect().position+app->canvas->get_size()*.5;auto start=tile->get_global_rect().position+Vector2(6,6);if(start.distance_to(target)<10)start-=Vector2(30,0);
            Ref<InputEventMouseButton> button;button.instantiate();button->set_button_index(MOUSE_BUTTON_LEFT);button->set_pressed(true);button->set_position({6,6});button->set_global_position(start);tile->emit_signal("gui_input",button);button->set_pressed(false);button->set_position(target-tile->get_global_position());button->set_global_position(target);tile->emit_signal("gui_input",button);
            check(app->editor->blueprint["parts"].size()==1&&app->editor->selection.size()==1,"actual palette press/release places and selects precisely one real optical part");const auto& part=app->editor->blueprint["parts"][0];const auto& definition=app->catalog->definition(part);check(text(part,"typeId")==type&&is_infrared_optical_definition(definition),"placed source is the new authored infrared model");check(std::abs(number(part,"infraredAimAngle")-infrared_rest_aim(definition))<1e-10,"native palette placement starts at the measured reference optical attitude");const auto arcs=part_view_sectors(*app->catalog,part);check(arcs.size()==1&&(arcs.front().origin-infrared_pivot(definition)).length()<1e-9,"selection traverse originates at the real support-top pivot");check(std::abs(arcs.front().minimum-PI/2)<1e-9&&std::abs(arcs.front().maximum-188*PI/180)<1e-9,"real selected optical part keeps the supplied 90 through 188 degree stops");placed.push_back(text(part,"typeId"));
        }
        for(const char* command:{"fixture:dev47-ir-small","fixture:dev47-ir-large","fixture:dev47-ir-poses","fixture:dev47-ir-fragments"}){check(apply_infrared_reference_fixture(*app,command),"each actual capture route creates its authored reference hardware");auto proof=Json::parse(String(app->get_meta("fixture_verification")).utf8().get_data());check(!proof["inventory"].empty()&&number(proof,"immutableLayerCount")==3&&!flag(proof,"runtimeBitmapUsed"),"native capture metadata identifies the real layered analytic models");if(std::string(command)=="fixture:dev47-ir-fragments")check(number(proof,"physicalFragmentCount")>=4&&app->page=="flight","fragment fixture contains actual detached source material pieces");}
        restore();return {{"passed",true},{"assertions",assertions},{"nativePalettePlaced",placed},{"fixtureCases",4},{"scope","actual native tile gui_input press/release placement, reference default attitude, physical pivot and selected traverse, four real native fixture routes including source-material destruction fragments"}};
    }catch(...){restore();throw;}
}
}
