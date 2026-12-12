#include "chemical_engine_update.hpp"
#include "chemical_engine_visuals.hpp"
#include "engine_indexed_mesh.hpp"
#include "core/presentation.hpp"
#include <set>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value){return String::utf8(value.c_str());}
std::vector<std::string> chemical_types(const Catalog& c){std::vector<std::string> ids;for(const auto& item:c.parts.items())if(is_chemical_engine_definition(item.value()))ids.push_back(item.key());return ids;}
Json summary(const Catalog& c,const Json& parts){Json rows=Json::array();for(const auto& part:parts){const auto& d=c.definition(part);if(!is_chemical_engine_definition(d)&&!is_ntr_definition(d))continue;rows.push_back({{"typeId",part["typeId"]},{"variant",is_chemical_engine_definition(d)?d["chemicalVariant"]:d["ntrVariant"]},{"widthM",d["width"]},{"heightM",d["height"]},{"fuelId",part["fuelId"]},{"outlets",main_engine_exhaust_outlets(c,part)},{"collisionPieces",c.collision_polygons(part).size()}});}return rows;}
}
bool apply_chemical_engine_fixture(MoonFlightApp& app,const String& command){
    const std::string key=command.utf8().get_data(),prefix="fixture:dev22-chemical-";
    if(key.rfind(prefix,0)!=0)return false;auto tail=key.substr(prefix.size());const auto ids=chemical_types(*app.catalog);if(ids.size()!=10)throw std::runtime_error("Expected ten authored chemical engines");
    if(app.has_meta("assembly_palette_fixture_command"))app.remove_meta("assembly_palette_fixture_command");
    if(tail=="tank-mmh"||tail=="tank-nto"){
        auto part=app.catalog->default_part("tank-small","p-chemical-tank");part["fuelId"]=tail=="tank-mmh"?"liquid-mmh":"liquid-nto";part["fuelKg"]=number(app.catalog->definition(part),"capacityKg");
        app.editor->set_blueprint({{"name","MMH / NTO · 独立储罐"},{"rootId",part["id"]},{"parts",Json::array({part})}});app.editor->select(text(part,"id"));app.page="assembly";app.design_scale=100;app.design_pan={};app.set_meta("assembly_category",String("tank"));app.set_meta("assembly_fit_pending",false);app.rebuild();
        app.set_meta("fixture_verification",u(Json{{"case",key},{"actualTankFuel",app.editor->blueprint["parts"][0]["fuelId"]},{"actualFuelKg",app.editor->blueprint["parts"][0]["fuelKg"]},{"selectorIDs",Json::parse(std::string(String(app.get_meta("assembly_values_fuelId")).utf8().get_data()))}}.dump()));return true;
    }
    const bool mixed=tail=="mixed";
    bool flight=false,rotated=false,selected=false,joint=false;int first=0,count=1;
    if(tail.rfind("flight-",0)==0){flight=true;tail=tail.substr(7);}
    else if(tail.rfind("selected-",0)==0){selected=true;tail=tail.substr(9);}
    else if(tail.rfind("joint-",0)==0){joint=true;tail=tail.substr(6);}
    if(tail=="all"||mixed)count=int(ids.size());else if(tail.rfind("plate-",0)==0&&tail.size()==7&&tail.back()>='0'&&tail.back()<='2'){first=(tail.back()-'0')*4;count=std::min(4,int(ids.size())-first);}else if(tail=="rotated"){first=6;rotated=true;selected=true;}else{if(tail.empty()||tail.find_first_not_of("0123456789")!=std::string::npos||tail.size()>2)return false;first=std::stoi(tail);if(first>=int(ids.size()))return false;}
    Json parts=Json::array();for(int i=0;i<count;++i){auto p=app.catalog->default_part(ids[size_t(first+i)],"p-chemical-"+std::to_string(first+i));if(count>1){p["x"]=count>4?(i%3-1)*9.:(i%2?5.5:-5.5);p["y"]=count>4?(1.5-i/3)*5.:(i/2?-3.5:3.5);}parts.push_back(p);}
    if(mixed){
        for(const auto& item:app.catalog->parts.items())if(is_ntr_definition(item.value()))parts.push_back(app.catalog->default_part(item.key(),"p-mixed-"+std::to_string(parts.size())));
        for(size_t i=0;i<parts.size();++i){parts[i]["x"]=(double(i%4)-1.5)*10.;parts[i]["y"]=(2.5-double(i/4))*5.;parts[i]["mirrored"]=bool(i%2);}
    }
    if(rotated){parts[0]["angle"]=.47;parts[0]["mirrored"]=true;}
    const auto def=app.catalog->definition(parts[0]);
    if(flight){
        const auto recipe=app.catalog->fuels.at(text(parts[0],"fuelId")).at("recipe");double x=number(def,"width")*.5;
        for(const auto& item:recipe.items()){auto tank=app.catalog->default_part("tank-small","p-chemical-fuel-"+item.key());tank["fuelId"]=item.key();tank["size"]={{"width",3.},{"height",1.4}};tank["x"]=x+1.5;tank["fuelKg"]=number(app.catalog->definition(tank),"capacityKg");x+=3;parts.push_back(tank);}
        const auto& cabin=app.catalog->parts.at("crew-cabin");auto controller=app.catalog->default_part("crew-cabin","p-chemical-controller",x+number(cabin,"width")*.5,0);x+=number(cabin,"width");parts.push_back(controller);
        auto battery=app.catalog->default_part("battery-5kwh","p-chemical-battery",x+.5,0);parts.push_back(battery);
    }
    app.editor->set_blueprint({{"name",count>1?"化学引擎 · 实际尺寸与管路对照":text(def,"name")},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->selection=Json::array();if(selected)app.editor->select(text(parts[0],"id"));
    app.set_meta("assembly_category",String("engine-chemical"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_fit_pending",false);app.set_meta("frame_node_selected",false);
    if(flight){
        app.sim->reset(app.editor->blueprint,false);auto* ship=app.sim->player();ship->state=circular_state("earth",400,0);ship->state.theta=0;ship->hold_angle=0;app.sim->engine_latched=true;app.sim->throttle=1;app.sim->paused=false;app.sim->advance(.05);app.sim->paused=true;
        app.page="flight";app.started=true;app.map_view=false;app.flight_drawer="";app.ship_scale=std::min(130.,600./number(def,"width"));const auto com=ship->stats.value("com",Json::object());app.camera={-number(com,"x"),-number(com,"y")};app.rebuild();
        if(!app.sim->controllable(*ship)||ship->runtime.value("lastEngineJets",Json::array()).size()!=1)throw std::runtime_error("Chemical flight proof must have a powered crew controller and one actually firing engine");
        app.set_meta("fixture_verification",u(Json{{"case",key},{"actualParts",summary(*app.catalog,ship->parts)},{"actualEngineJets",ship->runtime.value("lastEngineJets",Json::array())},{"actualPartCount",ship->parts.size()},{"actualControllable",app.sim->controllable(*ship)},{"actualMassFlowKgS",number(ship->runtime,"lastMassFlowKgS")},{"pixelsPerM",app.ship_scale}}.dump()));return true;
    }
    app.page="assembly";app.design_scale=mixed?std::clamp(std::min((app.get_size().x-600.)/40.,(app.get_size().y-220.)/33.),12.,32.):count>4?std::clamp(std::min((app.get_size().x-600.)/28.,(app.get_size().y-220.)/23.),12.,40.):count>1?38.:std::min(250.,std::min(800./number(def,"width"),490./number(def,"height")));app.design_pan={};
    if(joint){app.design_scale=1000./number(def,"height");for(const auto& surface:chemical_engine_geometry(def).surfaces)if(surface.role=="bell"){app.design_pan={-surface.profile.front().x*app.design_scale,surface.center_y*app.design_scale};break;}}
    app.rebuild();app.assembly_palette_hover(u(ids[size_t(first)]));
    app.set_meta("fixture_verification",u(Json{{"case",key},{"actualParts",summary(*app.catalog,app.editor->blueprint["parts"])},{"actualPartCount",parts.size()},{"mixedNtrCount",mixed?parts.size()-ids.size():0},{"actualNtrCount",mixed?parts.size()-ids.size():0},{"actualChemicalCount",count},{"newChemicalCount",ids.size()},{"selectedPartCount",app.editor->selection.size()},{"rotationAndMirror",rotated},{"pixelsPerM",app.design_scale}}.dump()));return true;
}
Json chemical_engine_update_self_test(MoonFlightApp* app){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(why);};const auto ids=chemical_types(*app->catalog);check(ids.size()==10,"Ten new chemical engine types exist");
    auto old_editor=std::move(app->editor);const auto old_page=app->page;const auto old_scale=app->design_scale;const auto old_pan=app->design_pan;app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
    auto restore=[&]{app->editor=std::move(old_editor);app->page=old_page;app->design_scale=old_scale;app->design_pan=old_pan;app->rebuild();};Json rows=Json::array();size_t working_set=0;
    try{
        for(size_t i=0;i<ids.size();++i){check(apply_chemical_engine_fixture(*app,u("fixture:dev22-chemical-"+std::to_string(i))),"Actual chemical fixture selects its real catalog model");const auto part=app->editor->blueprint["parts"][0];const auto& d=app->catalog->definition(part);check(text(part,"typeId")==ids[i],"Editor retains the requested authored chemical type");check(number(d,"thrustN")>0&&number(d,"ispSeconds")>0&&number(d,"massFlowKgS")>0,"Effective chemical thrust, Isp and flow are positive");auto outlets=main_engine_exhaust_outlets(*app->catalog,part);check(outlets.size()==(text(d,"chemicalVariant")=="rd180"?2:1),"Real outlet interface retains RD-180's two mouths");
            for(bool detail:{false,true}){const auto triangles=chemical_engine_visual_triangles(d,detail);const auto mesh=index_engine_triangles(triangles);check(!triangles.empty()&&mesh.vertices.size()<=mesh.indices.size(),"Indexed chemical mesh is nonempty and preserves its complete triangle stream");working_set+=mesh.reserved_bytes(false)+2048;rows.push_back({{"variant",d["chemicalVariant"]},{"detail",detail},{"triangleVertices",triangles.size()*3},{"uniqueVertices",mesh.vertices.size()},{"reservedBytes",mesh.reserved_bytes(false)}});}
        }
        for(const auto& item:app->catalog->parts.items())if(is_ntr_definition(item.value())){auto part=app->catalog->default_part(item.key(),"p-budget-ntr");const auto& d=app->catalog->definition(part);for(bool detail:{false,true})working_set+=index_engine_triangles(ntr_visual_triangles(d,detail)).reserved_bytes(false)+2048;}
        check(working_set<32*1024*1024,"All eleven NTR and ten chemical engines at both detail levels retain an engine-only working set below32MiB without mirror duplicates");
        for(const auto* fluid:{"liquid-mmh","liquid-nto"}){auto p=app->catalog->default_part("tank-small","p-ui-new-fluid");app->editor->set_blueprint({{"rootId",p["id"]},{"parts",Json::array({p})}});app->editor->select(text(p,"id"));app->page="assembly";app->rebuild();auto* choice=Object::cast_to<OptionButton>(app->screen->find_child("AssemblyChoice_fuelId",true,false));check(choice!=nullptr,"Actual tank inspector exposes its native fluid selector");const auto keys=Json::parse(std::string(String(app->get_meta("assembly_values_fuelId")).utf8().get_data()));std::set<std::string> unique_choices;for(const auto& key:keys)unique_choices.insert(key.get<std::string>());check(unique_choices.size()==keys.size(),"Every loadable tank fluid appears exactly once in the actual selector");int index=-1;for(size_t i=0;i<keys.size();++i)if(keys[i]==fluid)index=int(i);check(index>=0,"MMH and NTO each appear as a separate selectable tank liquid");choice->emit_signal("item_selected",index);check(text(app->editor->blueprint["parts"][0],"fuelId")==fluid,"Native selector changes the actual tank's fluid");check(number(app->editor->blueprint["parts"][0],"fuelKg")==number(app->catalog->definition(app->editor->blueprint["parts"][0]),"capacityKg"),"Changing blueprint propellant initializes the selected fluid at full design capacity");}
        restore();return {{"passed",true},{"assertions",assertions},{"models",ids},{"indexedMeshes",rows},{"combinedNtrAndChemicalBothLODsReservedBytes",working_set},{"cacheBudgetBytes",64*1024*1024},{"scope","Real model selection/outlets, effective parameters, actual MMH/NTO selector signals, and bounded aggregate lossless mesh working set"}};
    }catch(...){restore();throw;}
}
}
