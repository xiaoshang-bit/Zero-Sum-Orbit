#include "equipment_update_fixtures.hpp"
#include "godot/app.hpp"
using namespace moonflight;
namespace godot {
bool apply_equipment_update_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind!="equipment-battery")return false;
    auto battery=app.catalog->default_part("battery-5kwh","p-dev43-battery");
    const auto d=app.catalog->definition(battery);
    app.editor->set_blueprint({{"name","卫星电池组件 · 15 kWh"},{"rootId",battery["id"]},{"parts",Json::array({battery})}});
    app.editor->select(text(battery,"id"));app.page="assembly";
    app.set_meta("assembly_external_view",false);app.set_meta("assembly_fit_pending",false);
    app.set_meta("assembly_budget_open",false);app.preferences["showPartBoxes"]=true;
    app.design_scale=310;app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"partId",text(battery,"typeId")},{"widthM",number(d,"width")},{"heightM",number(d,"height")},{"capacityWh",number(d,"capacityWh")},{"chargeWh",number(battery,"chargeWh")},{"massKg",number(d,"dryMassKg")},{"hp",number(d,"hp")},{"costUSD",number(d,"baseCostUSD")}}.dump().c_str()));
    app.rebuild();return true;
}
}
