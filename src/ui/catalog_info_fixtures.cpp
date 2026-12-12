#include "catalog_info_fixtures.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/label.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_catalog_info_fixture(MoonFlightApp& app,const std::string& command){
    const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;
    const bool search=kind=="dev49-radar-search",tracking=kind=="dev49-radar-tracking";
    if(!search&&!tracking)return false;
    const std::string type=search?"radar-search-small":"radar-phased-large";
    const auto part=app.catalog->default_part(type,"p-radar-info");const auto& d=app.catalog->definition(part);
    const double range=number(d,search?"searchRangeKm":"trackingRangeKm");if(range!=(search?5000.:100000.))throw std::runtime_error("Radar information fixture has an outdated catalog range");
    app.editor->set_blueprint({{"name","雷达范围与组件介绍"},{"rootId","p-radar-info"},{"parts",Json::array({part})}});app.editor->select("p-radar-info");
    app.page="assembly";app.sim->paused=true;app.paused_before_menu=true;app.design_scale=search?130:35;app.design_pan={};app.set_meta("assembly_category",String("sensor"));app.set_meta("assembly_external_view",true);app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);
    app.rebuild();app.assembly_palette_hover(String::utf8(type.c_str()));
    auto* info=Object::cast_to<Label>(app.get_meta("assembly_preview_info").get_validated_object());if(!info)throw std::runtime_error("Real component information control is missing");
    const auto description=text(d,"description");const auto content=info->get_text();if(description.empty()||!content.contains(String::utf8(description.c_str()))||!content.contains(app.unit_value(range,"km",0)))throw std::runtime_error("Real component information omits current capability or description");
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"typeId",type},{"rangeKm",range},{"radarFalloffKm",number(d,"radarFalloffKm")},{"description",description},{"actualInformationText",std::string(content.utf8().get_data())},{"realControlMatched",true},{"scope","Actual current catalog and native component information label, not a sensor-physics range simulation"}}.dump().c_str()));return true;
}
}
