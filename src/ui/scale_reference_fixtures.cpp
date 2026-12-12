#include "scale_reference_fixtures.hpp"
#include "godot/app.hpp"
using namespace moonflight;
namespace godot {
bool apply_scale_reference_fixture(MoonFlightApp& app,const std::string& command){
    const bool tiny=command=="fixture:scale-crew-tiny",compact=command=="fixture:scale-crew-compact",long_cabin=command=="fixture:scale-crew-long",gallery=command=="fixture:scale-overview",fleet=command=="fixture:scale-default-fleet";
    if(!tiny&&!compact&&!long_cabin&&!gallery&&!fleet)return false;
    Json parts=Json::array();std::string selected="p-scale-crew";
    if(fleet){app.editor->set_blueprint(app.catalog->presets.at(1));for(const auto& p:app.editor->blueprint["parts"])if(text(app.catalog->definition(p),"category")=="crew"){selected=text(p,"id");break;}}
    else{
        auto cabin=app.catalog->default_part(long_cabin?"crew-cabin-long":"crew-cabin",selected);
        if(tiny)cabin["size"]={{"width",2.},{"height",2.}};
        if(gallery){cabin["x"]=1.;cabin["y"]=2.;auto small=app.catalog->default_part("crew-cabin","p-scale-tiny",-4.,2.);small["size"]={{"width",2.},{"height",2.}};parts.push_back(small);auto large=app.catalog->default_part("crew-cabin-long","p-scale-long",-2.,-3.);parts.push_back(large);parts.push_back(app.catalog->default_part("battery-5kwh","p-scale-battery",4.,.2));parts.push_back(app.catalog->default_part("solar-panel","p-scale-solar",4.,-3.));}
        parts.push_back(cabin);app.editor->set_blueprint({{"name",tiny?"2米小舱 · 无完整乘员位置":long_cabin?"长乘员舱 · 4人":gallery?"零件真实比例 · 同一米制视图":"紧凑乘员舱 · 2人"},{"rootId",selected},{"parts",parts}});
    }
    app.editor->select(selected);app.page="assembly";app.set_meta("assembly_external_view",false);app.set_meta("assembly_fit_pending",fleet);app.set_meta("assembly_budget_open",false);app.preferences["showPartBoxes"]=false;app.design_scale=gallery?75:tiny?190:long_cabin?130:150;app.design_pan={};
    Json inventory=Json::array();for(const auto& p:app.editor->blueprint["parts"]){const auto& d=app.catalog->definition(p);inventory.push_back({{"id",text(p,"id")},{"typeId",text(p,"typeId")},{"width",number(d,"width")},{"height",number(d,"height")},{"massKg",number(d,"dryMassKg")},{"crewCapacity",number(d,"crewCapacity")},{"crewCount",number(p,"crewCount")},{"crewUsableVolumeM3",number(d,"crewUsableVolumeM3")},{"crewAdultAccess",flag(d,"crewAdultAccess")}});}
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"legacyCiwsAbsent",!app.catalog->parts.contains("gun-ciws")},{"selected",selected},{"catalogParts",app.catalog->parts.size()}}.dump().c_str()));app.rebuild();return true;
}
}
