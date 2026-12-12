#include "rtg_reference_fixtures.hpp"
#include "rtg_visuals.hpp"
#include "godot/app.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_rtg_reference_fixture(MoonFlightApp& app,const std::string& kind){
    const bool gallery=kind=="rtg-reference",hot=kind=="rtg-hot";
    if(!gallery&&!hot&&kind!="rtg-050"&&kind!="rtg-150"&&kind!="rtg-500")return false;
    const std::string wanted=kind=="rtg-050"?"050":kind=="rtg-150"?"150":"500";
    Json parts=Json::array(),inventory=Json::array();double total_width=0,height=0;
    for(const char* variant:{"050","150","500"}){
        if(!gallery&&wanted!=variant)continue;
        const Json* found=nullptr;std::string id;
        for(const auto& item:app.catalog->parts.items())if(text(item.value(),"rtgVariant")==variant){found=&item.value();id=item.key();break;}
        if(!found)throw std::runtime_error("RTG fixture cannot find the reference variant");
        auto part=app.catalog->default_part(id,"p-rtg-"+std::string(variant));
        const auto& d=app.catalog->definition(part);total_width+=number(d,"width");height=std::max(height,number(d,"height"));parts.push_back(part);
    }
    const double gap=gallery?.12:0.;total_width+=gap*(parts.size()-1);double cursor=-total_width/2;
    for(auto& p:parts){const auto& d=app.catalog->definition(p);p["x"]=cursor+number(d,"width")/2;cursor+=number(d,"width")+gap;p["y"]=number(d,"height")/2-height/2;if(hot)p["temperatureK"]=1100.;
        const auto visual=rtg_visual_geometry(d,true);const auto collisions=rtg_collision_geometry(d);size_t vertices=0;for(const auto& ring:collisions)vertices+=ring.size();
        inventory.push_back({{"id",text(p,"id")},{"typeId",text(p,"typeId")},{"variant",text(d,"rtgVariant")},{"widthM",number(d,"width")},{"heightM",number(d,"height")},{"ratedGenerationW",number(d,"ratedGenerationW")},{"dryMassKg",number(d,"dryMassKg")},{"fasteners",visual.fasteners},{"finPanels",visual.fin_panels},{"edgeRails",visual.edge_rails},{"clampBrackets",visual.clamp_brackets},{"baseBraces",visual.base_braces},{"detailedTriangles",visual.triangles.size()},{"collisionPieces",collisions.size()},{"collisionVertices",vertices}});
    }
    app.editor->set_blueprint({{"name",gallery?"放射性同位素温差发电机 · 050 / 150 / 500":hot?"RTG-500 · 高温轮廓验证":"RTG-"+wanted+" · 参考细节"},{"rootId",parts.front()["id"]},{"parts",parts}});
    app.editor->selection.clear();if(!gallery)app.editor->select(text(parts.front(),"id"));
    app.page="assembly";app.design_pan={};app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";
    app.set_meta("assembly_external_view",true);app.set_meta("assembly_category",String("power"));app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);
    app.design_scale=std::clamp(std::min(std::max(240.,double(app.get_size().x)-780.)/total_width,std::max(160.,double(app.get_size().y)-290.)/height),12.,2000.);
    if(hot){
        app.sim->reset({{"name","RTG heat silhouette"},{"rootId",parts.front()["id"]},{"parts",parts}},false);auto* own=app.sim->player();if(!own)throw std::runtime_error("Missing RTG fixture body");for(auto& p:own->parts)p["temperatureK"]=1100.;own->state.theta=0;app.sim->paused=true;app.started=true;app.map_view=false;app.page="flight";app.ship_scale=450.;app.camera={};app.flight_drawer="";app.flight_part_id.clear();
    }
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"sourceView","front orthographic with all three bases on one plane"},{"physicalCoordinates",true},{"runtimeBitmapUsed",false},{"geometryDetailLod",true},{"imposedHotTemperatureK",hot?1100.:0.},{"scale",app.design_scale}}.dump().c_str()));
    app.rebuild();return true;
}
}
