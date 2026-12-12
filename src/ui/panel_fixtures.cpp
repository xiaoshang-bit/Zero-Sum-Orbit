#include "panel_fixtures.hpp"
#include "godot/app.hpp"
#include <map>
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_panel_fixture(MoonFlightApp& app,const std::string& kind){
    const std::map<std::string,std::string> closeups={{"panel-white","al-white"},{"panel-black","al-black"},{"panel-polished","al-polished"},{"panel-graphene","graphene-tube"},{"panel-nb-zr","nb-zr"},{"panel-graphite-copper","graphite-copper"},{"panel-nb-zr-zoom","nb-zr"},{"panel-solar-closeup","solar"}};
    const bool grid=kind=="panel-materials",solar=kind=="panel-solar",frame=kind=="panel-frame",turned=kind=="panel-rotated";
    if(!grid&&!solar&&!frame&&!turned&&!closeups.count(kind))return false;
    const std::vector<std::string> materials={"al-white","al-black","al-polished","graphene-tube","nb-zr","graphite-copper"};
    Json parts=Json::array(),inventory=Json::array();int count=grid?6:solar||frame||turned?3:1;
    for(int i=0;i<count;++i){
        bool is_solar=solar||(turned&&i==1)||(!grid&&!frame&&!turned&&closeups.at(kind)=="solar");
        auto p=app.catalog->default_part(is_solar?"solar-panel":"radiator-panel","p-panel-"+std::to_string(i),count==1?0:(i%3-1)*3.7,grid?(i<3?1.9:-1.9):0);
        p["size"]={{"width",3.2/.88},{"height",3.2}};p["panelCount"]=1;p["panelFrameMaterialId"]=(solar&&i==0)||(frame&&i==0)?"none":"aluminum";
        if(closeups.count(kind))p["panelFrameMaterialId"]="none";
        if(!is_solar)p["radiatorMaterialId"]=grid?materials[size_t(i)]:frame?"graphite-copper":turned?i==0?"nb-zr":"graphene-tube":closeups.at(kind);
        if(solar&&i==2){p["panelCount"]=3;p["size"]["height"]=1.1;}
        if(frame&&i==2){p["panelCount"]=3;p["size"]["height"]=1.1;p["radiatorDeployment"]=.45;}
        if(turned){p["angle"]=(i-1)*.35;p["mirrored"]=true;if(i==2){p["panelCount"]=3;p["size"]["height"]=1.1;p["radiatorDeployment"]=.55;}}
        const auto& d=app.catalog->definition(p);inventory.push_back({{"id",text(p,"id")},{"solar",is_solar},{"material",text(p,is_solar?"solarMaterialId":"radiatorMaterialId",is_solar?"reference-cell":"al-white")},{"frame",text(p,"panelFrameMaterialId")},{"shape",text(d,"panelShape")},{"leaves",number(d,"panelCount")},{"width",number(d,"designWidth")},{"height",number(d,"designHeight")}});parts.push_back(p);
    }
    app.editor->set_blueprint({{"name","散热板与太阳能板程序材质"},{"rootId","p-panel-0"},{"parts",parts}});app.editor->select("p-panel-0");app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String(solar?"power":"thermal"));app.set_meta("assembly_fit_pending",false);app.design_scale=grid?85:count>1?88:kind=="panel-nb-zr-zoom"?1000:190;app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"perimeterFrame",true},{"procedural",true},{"scale",app.design_scale}}.dump().c_str()));app.rebuild();return true;
}
Json panel_ui_self_test(MoonFlightApp* app){
    int checks=0;auto check=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(std::string("Panel UI: ")+why);};
    auto named=[&](const char* name){return app->screen->find_child(String(name),true,false);};
    auto select=[&](const char* field,const std::string& id){auto name=String("AssemblyChoice_")+String(field);auto* choice=Object::cast_to<OptionButton>(app->screen->find_child(name,true,false));check(choice!=nullptr,"native material control exists");auto values=Json::parse(std::string(String(app->get_meta(String("assembly_values_")+String(field),String("[]"))).utf8().get_data()));int index=-1;for(size_t i=0;i<values.size();++i)if(values[i]==id)index=int(i);check(index>=0,"requested material option exists");choice->select(index);choice->emit_signal("item_selected",index);app->rebuild();};
    auto radiator=app->catalog->default_part("radiator-panel","p-panel-ui");app->editor->set_blueprint({{"rootId","p-panel-ui"},{"parts",Json::array({radiator})}});app->editor->select("p-panel-ui");app->page="assembly";app->rebuild();const auto baseline=app->editor->blueprint;
    auto* materials=Object::cast_to<OptionButton>(named("AssemblyChoice_radiatorMaterialId"));check(materials&&materials->get_item_count()==6,"six radiator surface options");check(named("AssemblyPanelFrameNote")!=nullptr,"perimeter frame explanation is visible");
    select("radiatorMaterialId","nb-zr");check(text(app->editor->blueprint["parts"][0],"radiatorMaterialId")=="nb-zr","niobium zirconium selection changes the real blueprint");const auto niobium=app->editor->blueprint;check(number(app->catalog->definition(niobium["parts"][0]),"emissivity")>0,"new radiator participates in thermal definition");app->editor->undo();check(app->editor->blueprint==baseline,"surface selection is one complete undo");app->editor->redo();check(app->editor->blueprint==niobium,"surface selection redo survives rebuild");app->rebuild();
    select("radiatorMaterialId","graphite-copper");select("panelFrameMaterialId","none");check(text(app->editor->blueprint["parts"][0],"panelFrameMaterialId")=="none","frame can be removed independently");select("panelFrameMaterialId","aluminum");check(text(app->editor->blueprint["parts"][0],"radiatorMaterialId")=="graphite-copper","frame change preserves radiator surface");
    auto solar_part=app->catalog->default_part("solar-panel","p-solar-ui");app->editor->set_blueprint({{"rootId","p-solar-ui"},{"parts",Json::array({solar_part})}});app->editor->select("p-solar-ui");app->rebuild();select("solarMaterialId","reference-cell");select("panelFrameMaterialId","none");check(named("AssemblyChoice_solarShape")==nullptr,"retired round solar shape has no creation control");select("panelFrameMaterialId","aluminum");const auto& p=app->editor->blueprint["parts"][0];check(text(p,"solarMaterialId")=="reference-cell"&&text(p,"panelFrameMaterialId")=="aluminum","solar face and frame retain independent materials");check(text(app->catalog->definition(p),"panelShape")=="rectangle","current solar panels are rectangular");
    return {{"passed",true},{"assertions",checks}};
}
}
