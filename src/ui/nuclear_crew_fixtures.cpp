#include "assembly_gesture_test.hpp"
#include "nuclear_crew_fixtures.hpp"
#include "godot/app.hpp"
#include "core/reactor.hpp"
#include "core/systems.hpp"
#include "core/tank_materials.hpp"
#include "core/armor_frame.hpp"
#include "reactor_information.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_nuclear_crew_fixture(MoonFlightApp& app,const std::string& kind){
    const bool metric_hatch=kind=="dev43-crew-hatch"||kind=="dev43-crew-hatch-close"||kind=="dev43-crew-hatch-extreme"||kind=="dev43-crew-hatch-rotated";
    if(metric_hatch){
        auto part=app.catalog->default_part("crew-cabin-long","p-crew-metric");part["size"]={{"width",7.0},{"height",3.2}};part["tankMaterial"]="white";part["crewCount"]=0;
        const bool rotated=kind=="dev43-crew-hatch-rotated";if(rotated){part["angle"]=.51;part["mirrored"]=true;}
        app.editor->set_blueprint({{"name","乘员舱检修口 · 高倍缩放材质验证"},{"rootId","p-crew-metric"},{"parts",Json::array({part})}});app.editor->selection.clear();
        const double ppm=kind=="dev43-crew-hatch-extreme"?100000.:kind=="dev43-crew-hatch"?1200.:12000.;const auto focus=rotate({.38,rotated?.51:-.51},rotated?.51:0.);
        app.page="assembly";app.design_scale=ppm;app.design_pan={-focus.x*ppm,focus.y*ppm};app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";
        app.set_meta("assembly_category",String("crew"));app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);app.set_meta("assembly_external_view",true);
        app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"pixelsPerMetre",ppm},{"focusLocalM",Json::array({.38,-.51})},{"sizeM",Json::array({7.,3.2})},{"mirrored",rotated},{"angleRad",rotated?.51:0.},{"selectionEmpty",true},{"surfaceCoordinates","float32 local metres and dimensions"}}.dump().c_str()));app.rebuild();return true;
    }
    const bool damage=kind=="reactor-hit"||kind=="reactor-penetrated"||kind=="reactor-destroyed";
    const bool reactor_details=kind=="dev35-reactor-details",crew_details=kind=="dev35-crew-details";
    const bool materials=kind=="crew-materials",models=kind=="reactor-models"||reactor_details,crew=materials||crew_details||kind=="crew-reference"||kind=="crew-frame"||kind=="crew-sized"||kind=="crew-rotated";
    const bool hot=kind=="reactor-hot-shutdown",single=kind=="reactor-40"||kind=="reactor-100"||kind=="reactor-500"||hot;
    if(!damage&&!models&&!crew&&!single)return false;
    if(damage){
        const bool through=kind=="reactor-penetrated",destroyed=kind=="reactor-destroyed";
        app.cancel_laboratory();app.lab_running=false;
        auto target=app.catalog->default_part("generator-fission","p-reactor-target");
        Json blueprint={{"name","反应堆真实撞击验证"},{"rootId","p-reactor-target"},{"parts",Json::array({target})}};
        app.lab_parameters={{"blueprint",blueprint},{"sourceBlueprint",blueprint},{"targetPartId","p-reactor-target"},{"mode","impact"},{"kind",destroyed?"block":"sphere"},{"massKg",destroyed?20.:through?.5:.05},{"speedMS",destroyed?2000.:200.},{"widthM",through?.07:.08},{"heightM",through?.07:.08},{"materialId","M-14"},{"face","top"},{"angleDeg",0.},{"offsetM",0.},{"restitution",.2},{"recordTimeline",true}};
        app.lab_session=std::make_shared<LaboratorySession>(*app.catalog,app.lab_parameters);Json contact;
        for(int i=0;i<250;++i){app.lab_session->advance(.01,0);auto report=app.lab_session->report(false);for(const auto& event:report["events"])if(event.contains("energyJ")&&event.contains("contactNormal")){contact=event;break;}if(!contact.empty())break;}
        if(contact.empty())throw std::runtime_error("Reactor fixture missed real physical target");
        app.lab_session->advance(destroyed?.08:.05,0);auto report=app.lab_session->report();
        int open=0,broken=0,fragments=0;Json states=Json::array();
        for(const auto& p:report["parts"]){if(flag(p,"destroyed"))++broken;for(const auto& site:p.value("cppImpactSites",Json::array()))if(flag(site,"penetrated"))++open;states.push_back({{"id",text(p,"id")},{"reactorStatus",text(p,"reactorStatus")},{"reactorScrammed",flag(p,"reactorScrammed")},{"decayHeatW",reactor_decay_heat(p)}});}
        for(const auto& p:report.value("debris",Json::array()))if(flag(p,"cppFragment"))++fragments;
        if(destroyed?broken==0||fragments==0:through?open==0||broken!=0:open!=0||broken!=0)throw std::runtime_error("Reactor real impact consequence differs from fixture name");
        if(through&&(states.empty()||!flag(states[0],"reactorScrammed")))throw std::runtime_error("Real reactor penetration did not stop generation");
        Json proof={{"case",kind},{"realPhysics",true},{"contact",contact},{"captureAgeS",number(report,"time")-number(contact,"time")},{"openSites",open},{"destroyedParts",broken},{"fragments",fragments},{"reactorStates",states}};
        app.lab_elapsed=number(report,"time");report["live"]=true;app.lab_parameters["lastReport"]=report;
        app.page="lab";app.started=true;app.map_view=false;app.sim->paused=true;app.paused_before_menu=true;app.flight_drawer="";app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;
        app.set_meta("lab_source",String("power"));app.set_meta("lab_weapon_family",String("impact"));app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);app.set_meta("lab_cutaway",false);app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",destroyed?60.:170.);app.set_meta("lab_view_pan",Vector2());
        app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));app.rebuild();return true;
    }
    Json parts=Json::array(),inventory=Json::array();int count=materials?9:models||kind=="crew-frame"||kind=="crew-sized"?3:1;
    const char* types[]={"generator-fission","generator-fission-100","generator-fission-500"};
    for(int i=0;i<count;++i){
        auto type=crew?"crew-cabin-long":models?types[i]:kind=="reactor-100"?types[1]:kind=="reactor-500"?types[2]:types[0];
        auto p=app.catalog->default_part(type,"p-nc-"+std::to_string(i),count>1?(i-1)*(crew?5.3:6.):0,0);
        if(crew){p["crewFrame"]=kind=="crew-frame"&&i>0;if(kind=="crew-frame"&&i==2)p["armor"]=Json::array({{{"id","a-crew-fixture"},{"materialId","M-01"},{"thicknessMm",5},{"gapMm",0}}});if(kind=="crew-sized"){p["size"]={{"width",2.+i*2.},{"height",2.5}};p["crewCount"]=1;}if(kind=="crew-reference")p["angle"]=PI/2;if(kind=="crew-rotated"){p["crewFrame"]=true;p["angle"]=.35;p["mirrored"]=true;}}
        if(crew_details){p["size"]={{"width",7.0},{"height",3.2}};p["tankMaterial"]="carbon-fiber";p["crewCount"]=0;}
        if(materials){p["tankMaterial"]=text(tank_material_options()[size_t(i)],"id");p["x"]=(i%3-1)*5.3;p["y"]=(1-i/3)*3.2;p["size"]={{"width",4.5},{"height",2.5}};}
        const auto& d=app.catalog->definition(p);inventory.push_back({{"type",type},{"width",number(d,"width")},{"height",number(d,"height")},{"powerW",number(d,"ratedGenerationW")},{"capacity",number(d,"crewCapacity")},{"crew",number(p,"crewCount")},{"crewFrame",flag(p,"crewFrame")},{"material",text(d,"tankMaterial")}});parts.push_back(p);
    }
    app.editor->set_blueprint({{"name",crew?crew_details?"乘员舱结构细节":"乘员舱尺寸、框架与装甲":"核裂变电源 · 400 kW / 1 MW / 5 MW"},{"rootId","p-nc-0"},{"parts",parts}});app.editor->select("p-nc-0");app.page="assembly";app.set_meta("assembly_category",String(crew?"crew":"power"));app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);app.design_pan={};app.design_scale=materials?60.:count>1?crew?65.:70.:crew_details?115.:crew?150.:kind=="reactor-40"?195.:kind=="reactor-100"?95.:75.;
    if(hot){
        app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();auto& p=ship->parts[0];const auto& d=app.catalog->definition(p);advance_reactor(p,d,3600);p["temperatureK"]=1150.;reactor_shutdown(p,d,"penetrated",true);ship->state=circular_state("earth",400,0);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=195;app.camera={};app.flight_drawer="parts";app.flight_part_id=text(p,"id");
    }
    size_t independent_frames=0;for(const auto& part:app.editor->blueprint["parts"]){independent_frames+=is_armor_frame(part);if(crew&&!is_armor_frame(part)&&(part.contains("crewFrame")||!part.value("armor",Json::array()).empty()))throw std::runtime_error("Crew fixture failed to migrate integral protection");}if((kind=="crew-frame"&&independent_frames!=2)||(kind=="crew-rotated"&&independent_frames!=1))throw std::runtime_error("Crew fixture has no independent protection frame");
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"referenceProcedural",true},{"structuralDetailRevision",35},{"extraSurfaceMeshVertices",0},{"hardwareDetailUsesDerivativeLOD",true},{"structuralDetailShadows",false},{"initialTemperatureK",hot?1150.:285.},{"priorOperatingSeconds",hot?3600.:0.},{"initialStateFixture",hot},{"legacyProtectionInputMigrated",kind=="crew-frame"||kind=="crew-rotated"},{"independentFrameCount",independent_frames}}.dump().c_str()));app.rebuild();return true;
}
Json nuclear_crew_ui_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(std::string("Nuclear/crew UI: ")+why);};
    auto button=[&](const char* name){auto* b=Object::cast_to<Button>(app->screen->find_child(String(name),true,false));require(b!=nullptr,name);return b;};
    auto p=app->catalog->default_part("crew-cabin-long","p-crew-ui");app->editor->set_blueprint({{"rootId","p-crew-ui"},{"parts",Json::array({p})}});app->editor->select("p-crew-ui");app->page="assembly";app->rebuild();
    require(app->property_width&&app->property_height,"crew dimensions are editable");require(!app->screen->find_child("AssemblyArmorSection",true,false)&&!app->screen->find_child("AssemblyCrewFrame",true,false),"crew body no longer exposes integral frame or armor controls");require(!app->screen->find_child("AssemblyCreateArmorFrame",true,false),"crew inspector has no frame creation shortcut");
    const double bare_mass=number(app->catalog->definition(app->editor->blueprint["parts"][0]),"dryMassKg");
    for(size_t i=0;i<tank_material_options().size();++i){auto* choice=Object::cast_to<OptionButton>(app->screen->find_child("AssemblyChoice_tankMaterial",true,false));require(choice&&choice->get_item_count()==9,"crew uses the nine shared tank materials");choice->select(int(i));choice->emit_signal("item_selected",int(i));app->rebuild();const auto& material_part=app->editor->blueprint["parts"][0];const auto& d=app->catalog->definition(material_part);require(text(material_part,"tankMaterial")==text(tank_material_options()[i],"id"),"native shared material signal edits crew body");require(number(d,"dryMassKg")==bare_mass&&number(d,"armorMassKg")==0,"shared body finish never creates physical armor");if(number(d,"tankProtectionMm")>0)require(number(d,"tankMaterialCostUSD")>0,"reinforced crew finish includes equivalent material cost");}
    auto frame_id=drag_frame_from_palette_for_test(app,"p-crew-ui");auto frame=[&]()->Json{for(const auto& part:app->editor->blueprint["parts"])if(text(part,"id")==frame_id)return part;return nullptr;};require(app->editor->blueprint["parts"].size()==2&&is_armor_frame(frame())&&armor_frame_anchor(*app->catalog,frame(),app->editor->blueprint["parts"])=="p-crew-ui","native frame signal creates and fits a separate hollow crew frame");require(!button("AssemblyArmorAdd")->is_disabled(),"independent crew frame unlocks its armor editor");button("AssemblyArmorAdd")->emit_signal("pressed");require(frame().value("armor",Json::array()).size()==1&&app->editor->blueprint["parts"][0].value("armor",Json::array()).empty(),"native armor signal adds an actual layer to the frame and preserves the cabin body");
    button("AssemblyArmorRemove")->emit_signal("pressed");require(frame().value("armor",Json::array()).empty(),"native armor removal updates the separate frame");app->editor->delete_selected();app->editor->select("p-crew-ui");app->rebuild();require(app->editor->blueprint["parts"].size()==1&&!app->editor->blueprint["parts"][0].contains("crewFrame"),"independent frame removal leaves a cabin without legacy integral frame fields");
    const auto baseline=app->editor->blueprint;const double capacity=number(app->catalog->definition(baseline["parts"][0]),"crewCapacity"),manifest=number(baseline["parts"][0],"crewCount");
    app->property_width->set_value(8.);app->rebuild();const auto larger=app->editor->blueprint;double enlarged=number(app->catalog->definition(larger["parts"][0]),"crewCapacity");require(enlarged>capacity&&enlarged==std::floor(enlarged),"native dimension signal raises whole-person capacity");require(number(larger["parts"][0],"crewCount")==manifest,"resizing does not create people");app->editor->undo();require(app->editor->blueprint==baseline,"crew resize undo is complete");app->editor->redo();require(app->editor->blueprint==larger,"crew resize redo is complete");app->rebuild();
    auto* occupants=Object::cast_to<SpinBox>(app->screen->find_child("AssemblyCrewCount",true,false));require(occupants&&occupants->is_using_rounded_values()&&occupants->get_step()==1,"occupant control uses whole people");
    for(const char* type:{"generator-fission","generator-fission-100","generator-fission-500"}){auto reactor=app->catalog->default_part(type,"p-reactor-ui");app->editor->set_blueprint({{"rootId","p-reactor-ui"},{"parts",Json::array({reactor})}});app->editor->select("p-reactor-ui");app->rebuild();require(app->screen->find_child("AssemblyReactorNote",true,false)!=nullptr,"reactor electrical/thermal explanation exists");const auto& d=app->catalog->definition(reactor);require(number(d,"ratedGenerationW")==(std::string(type)=="generator-fission"?400000.:std::string(type)=="generator-fission-100"?1000000.:5000000.),"reactor catalog entry exists");auto operating=reactor;advance_reactor(operating,d,3600);reactor_shutdown(operating,d,"penetrated",true);auto info=reactor_information(operating,d);require(info.contains(String::utf8("衰变热"))&&info.contains(String::utf8("锁定")),"reactor status explains decay heat and locked damage");}
    return {{"passed",true},{"assertions",checks}};
}
}
