#include "ntr_update_ui.hpp"
#include "core/presentation.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
std::vector<std::string> ntr_types(const Catalog& catalog){std::vector<std::string> result;for(const auto& item:catalog.parts.items())if(!text(item.value(),"ntrVariant").empty())result.push_back(item.key());return result;}
String u(const std::string& value){return String::utf8(value.c_str());}
Json fixture_parts(const Catalog& catalog,const std::vector<std::string>& types,int first,int count){
    Json parts=Json::array();for(int i=0;i<count&&first+i<int(types.size());++i){auto p=catalog.default_part(types[size_t(first+i)],"p-ntr-"+std::to_string(first+i));if(count>1){p["x"]=(i%2?1.:-1.)*6.7;p["y"]=(i/2? -1.:1.)*4.5;}parts.push_back(p);}return parts;
}
Json actual_part_summary(const Catalog& catalog,const Json& parts){Json summary=Json::array();for(const auto& p:parts){const auto& d=catalog.definition(p);summary.push_back({{"typeId",p["typeId"]},{"widthM",d["width"]},{"heightM",d["height"]},{"fuelId",p["fuelId"]},{"engineId",p["engineId"]},{"nozzle",exhaust_outlet(catalog,p)},{"collisionPolygons",catalog.collision_polygons(p).size()}});}return summary;}
}
bool apply_ntr_update_fixture(MoonFlightApp& app,const String& command){
    if(command=="fixture:dev21-ntr-hot"||command=="fixture:dev21-ntr-damaged"){
        app.action("fixture:visual-ntr");auto* ship=app.sim->player();Json actual=Json::array();
        if(!ship)throw std::runtime_error("NTR rendering fixture has no actual flight ship");
        for(auto& part:ship->parts){const auto& def=app.catalog->definition(part);if(text(def,"ntrVariant").empty())continue;
            const bool damaged=command.ends_with("damaged");part["temperatureK"]=damaged?285.:1200.;part["health"]=number(def,"hp")*(damaged?.7:1.);
            if(damaged){part["breached"]=true;part["cppImpactSites"]=Json::array({{{"x",-number(def,"width")*.25},{"y",0.},{"radiusM",number(def,"height")*.08},{"penetrated",true},{"kind","kinetic"}}});}
            auto com=ship->stats.value("com",Json::object());app.camera=rotate(Vec2d{number(part,"x")-number(com,"x"),number(part,"y")-number(com,"y")},ship->state.theta);app.ship_scale=90.;actual.push_back({{"id",text(part,"id")},{"typeId",text(part,"typeId")},{"temperatureK",part["temperatureK"]},{"punctured",damaged}});
        }
        if(actual.empty())throw std::runtime_error("NTR rendering fixture must contain its new engine");
        app.set_meta("fixture_verification",u(Json{{"case",std::string(command.utf8().get_data())},{"actualNtrParts",actual},{"actualPartCount",ship->parts.size()},{"pixelsPerM",app.ship_scale}}.dump()));if(app.canvas)app.canvas->queue_redraw();return true;
    }
    const std::string key=command.utf8().get_data(),prefix="fixture:dev20-ntr-";const bool all=key=="fixture:dev21-ntr-all";if(!all&&key.rfind(prefix,0)!=0)return false;auto tail=all?std::string("all"):key.substr(prefix.size());auto types=ntr_types(*app.catalog);if(types.size()!=11)throw std::runtime_error("Expected all eleven new NTR models");
    int first=0,count=1;bool rotated=false,clean=false;if(tail.rfind("clean-",0)==0){clean=true;tail=tail.substr(6);}
    if(all){count=int(types.size());clean=true;}else if(tail=="plate-0"||tail=="plate-1"||tail=="plate-2"){first=(tail.back()-'0')*4;count=std::min(4,int(types.size())-first);}else if(tail=="rotated"){rotated=true;first=6;}else{if(tail.empty()||tail.size()>2||tail.find_first_not_of("0123456789")!=std::string::npos)return false;first=std::stoi(tail);if(first>=int(types.size()))return false;}
    auto parts=fixture_parts(*app.catalog,types,first,count);if(rotated){parts[0]["angle"]=.47;parts[0]["mirrored"]=true;}
    if(all)for(size_t i=0;i<parts.size();++i){parts[i]["x"]=(int(i)%3-1)*11.;parts[i]["y"]=(1.5-int(i)/3)*7.;}
    const auto& def=app.catalog->definition(parts[0]);app.editor->set_blueprint({{"name",count>1?std::string("NTR · 独立结构与实际尺寸对照"):text(def,"name")},{"rootId",parts[0]["id"]},{"parts",parts}});if(count==1&&!clean)app.editor->select(text(parts[0],"id"));else app.editor->selection=Json::array();
    app.page="assembly";app.design_scale=all?std::clamp(std::min((app.get_size().x-650.)/33.,(app.get_size().y-250.)/27.),12.,42.):count>1?32.:std::min(180.,std::min(800./number(def,"width"),490./number(def,"height")));app.design_pan={};app.set_meta("assembly_category",String("engine-ntr"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_fit_pending",false);app.set_meta("frame_node_selected",false);app.rebuild();app.assembly_palette_hover(u(types[size_t(first)]));
    app.set_meta("fixture_verification",u(Json{{"case",key},{"newNtrCount",types.size()},{"actualParts",actual_part_summary(*app.catalog,app.editor->blueprint["parts"])},{"rotationAndMirror",rotated},{"pixelsPerM",app.design_scale},{"exteriorView",true},{"selectedPartCount",app.editor->selection.size()}}.dump()));return true;
}
Json ntr_update_ui_self_test(MoonFlightApp* app){
    int checks=0;auto check=[&](bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(std::string("NTR update UI: ")+why);};auto types=ntr_types(*app->catalog);check(types.size()==11,"exactly eleven image-backed models are available");
    for(const char* old:{"engine-ntr-pewee","engine-ntr-compact","engine-ntr-transfer","engine-ntr-heavy","engine-ntr-methane"})check(!app->catalog->parts.contains(old),"retired engines cannot appear in the palette");
    auto old_editor=std::move(app->editor);auto old_page=app->page;const auto old_scale=app->design_scale;const auto old_pan=app->design_pan;app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());auto restore=[&]{app->editor=std::move(old_editor);app->page=old_page;app->design_scale=old_scale;app->design_pan=old_pan;app->rebuild();};
    try{
        for(size_t index=0;index<types.size();++index){check(apply_ntr_update_fixture(*app,u("fixture:dev20-ntr-"+std::to_string(index))),"the production assembly fixture loads each model");app->rebuild();app->refresh_assembly_preview();check(String(app->get_meta("assembly_preview_type"))==u(types[index]),"rebuilding the real page preserves a valid engine preview instead of resetting to the first chemical engine");
            auto value=app->get_meta("assembly_preview_info");auto* info=value.get_type()==Variant::OBJECT?Object::cast_to<Label>(value.get_validated_object()):nullptr;check(info!=nullptr,"the native palette preview has a live description label");const auto description=info->get_text();const auto p=app->editor->blueprint["parts"][0];const auto& d=app->catalog->definition(p);
            check(text(p,"typeId")==types[index],"selection retains the exact new engine type");check(description.contains(u("工质"))&&description.contains(u("额定流量")),"each engine exposes its actual independent propellant and flow");check(description.contains(u("反应堆热功率"))&&description.contains(u("非发电")),"thermal reactor power is identified separately from electricity");check(description.contains(u("出口工质温度")),"exhaust gas temperature is visible");check(number(d,"thrustN")>0&&number(d,"ispSeconds")>0,"descriptions use the effective catalog performance");check(number(d,"ratedGenerationW")==0,"none of the new NTR engines silently generates electricity");
            auto outlet=exhaust_outlet(*app->catalog,p);check(std::isfinite(number(outlet,"x"))&&std::isfinite(number(outlet,"y"))&&number(outlet,"radius")>0,"production exhaust outlet is finite");
        }
        restore();return {{"passed",true},{"assertions",checks},{"models",types},{"scope","actual native engine palette previews and selection, retired entry removal, independent propellant/flow and thermal-versus-electrical descriptions"}};
    }catch(...){restore();throw;}
}
}
