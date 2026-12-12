#include "rcs_reference_preview.hpp"
#include "godot/app.hpp"
#include "core/rcs_geometry.hpp"
using namespace moonflight;
namespace godot {
bool apply_rcs_reference_preview(MoonFlightApp& app,const std::string& command){
    const std::map<std::string,std::string> variants={{"hydrazine","rcs-hydrazine-180mm"},{"hall-xenon","rcs-hall-xenon-200mm"},{"cold-nitrogen","rcs-cold-nitrogen-120mm"},{"af-m315e","rcs-green-afm315e-220mm"},{"mmh-nto","rcs-mmh-nto-260mm"},{"large-hydrogen","rcs-large-hydrogen-600mm"},{"large-methalox","rcs-large-methalox-500mm"}};
    if(command=="fixture:dev35-rcs-upgrade-overview"){
        const std::vector<std::string> order={"hydrazine","hall-xenon","cold-nitrogen","af-m315e","mmh-nto","large-hydrogen","large-methalox"};
        Json parts=Json::array(),inventory=Json::array();
        for(size_t i=0;i<order.size();++i){const auto& variant=order[i];const double x=i<5?(double(i)-2)*.7:(i==5?-.95:.95),y=i<5?.65:-.65;auto p=app.catalog->default_part(variants.at(variant),"p-resized-rcs-"+std::to_string(i),x,y);p["rcsDirectionCount"]=1;const auto& d=app.catalog->definition(p);const auto& g=rcs_geometry(d);
            inventory.push_back({{"id",text(p,"id")},{"variant",variant},{"singleWidthM",g.single_width},{"singleHeightM",g.single_height},{"widthM",number(d,"width")},{"heightM",number(d,"height")},{"baseCostUSD",number(d,"baseCostUSD")},{"nozzlePowerW",number(d,"nozzlePowerW")},{"idlePowerW",number(d,"idlePowerW")},{"minimumOperatingPowerW",number(d,"minimumOperatingPowerW")},{"powerW",number(d,"powerW")},{"dryMassKg",number(d,"dryMassKg")},{"forceN",number(d,"forceN")},{"ispSeconds",number(d,"ispSeconds")},{"collisionPieces",g.collision.size()},{"nozzleCount",g.nozzles.size()}});parts.push_back(std::move(p));
        }
        for(auto& part:parts){part["x"]=number(part,"x")*2;part["y"]=number(part,"y")*2;}
        app.editor->set_blueprint({{"name","RCS 升级"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->select("p-resized-rcs-5");app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("components"));app.set_meta("assembly_fit_pending",false);
        const double available_width=std::max(180.,double(app.get_size().x)-780.),available_height=std::max(160.,double(app.get_size().y)-260.);app.design_scale=std::clamp(std::min(available_width/6.8,available_height/4.8),20.,200.);app.design_pan={};
        app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"allSevenFamilies",true},{"sameMetricScale",true},{"referenceVersion","dev34"},{"linearMultiplier",2.},{"thrustMultiplier",4.},{"massMultiplier",8.},{"costMultiplier",8.},{"idlePowerMultiplier",2.},{"hydrogenNozzlePowerW",2000000},{"scale",app.design_scale},{"bakedBitmapUsed",false}}.dump().c_str()));app.rebuild();return true;
    }
    const std::string prefix=command.rfind("fixture:dev27-rcs-",0)==0?"fixture:dev27-rcs-":"fixture:dev26-rcs-";if(command.compare(0,prefix.size(),prefix)!=0)return false;const auto variant=command.substr(prefix.size());auto found=variants.find(variant);if(found==variants.end())return false;
    Json parts=Json::array(),inventory=Json::array();double total=0;const double gap=.055;
    for(int mode=1;mode<=3;++mode){auto p=app.catalog->default_part(found->second,"p-rcs-reference-"+std::to_string(mode));p["rcsDirectionCount"]=mode;const auto& d=app.catalog->definition(p);const auto& g=rcs_geometry(d);total+=g.bounds_max.x-g.bounds_min.x+gap;parts.push_back(std::move(p));}
    total-=gap;double cursor=-total/2;
    for(auto& p:parts){const auto& d=app.catalog->definition(p);const auto& g=rcs_geometry(d);p["x"]=cursor-g.bounds_min.x;p["y"]=-(g.bounds_min.y+g.bounds_max.y)/2;cursor+=g.bounds_max.x-g.bounds_min.x+gap;
        Json nozzles=Json::array();for(const auto& n:g.nozzles)nozzles.push_back({{"outlet",{{"x",n.outlet.x},{"y",n.outlet.y}}},{"throat",{{"x",n.throat.x},{"y",n.throat.y}}},{"radiusM",n.outlet_radius},{"forceAngle",n.force_angle}});
        inventory.push_back({{"id",text(p,"id")},{"variant",variant},{"directionCount",number(p,"rcsDirectionCount")},{"singleHeightM",g.single_height},{"singleWidthM",g.single_width},{"bodySurfaces",g.surfaces.size()},{"pipes",g.pipes.size()},{"fasteners",g.fasteners.size()},{"collisionPieces",g.collision.size()},{"mountHoles",g.mount_holes.size()},{"nozzles",nozzles},{"boundsMin",{{"x",g.bounds_min.x},{"y",g.bounds_min.y}}},{"boundsMax",{{"x",g.bounds_max.x},{"y",g.bounds_max.y}}}});
    }
    app.editor->set_blueprint({{"name",text(app.catalog->parts.at(found->second),"name")+" · 单向 / 右双向 / 左右三向"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->select("p-rcs-reference-1");app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("components"));app.set_meta("assembly_fit_pending",false);
    const double available_width=std::max(240.,double(app.get_size().x)-780.),available_height=std::max(160.,double(app.get_size().y)-260.);double tallest=0;for(const auto& p:parts){const auto& g=rcs_geometry(app.catalog->definition(p));tallest=std::max(tallest,g.bounds_max.y-g.bounds_min.y);}app.design_scale=std::clamp(std::min(std::min(1080.,available_width)/total,available_height/std::max(.01,tallest)),100.,2600.);app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"variant",variant},{"inventory",inventory},{"hardwareReferenceOnly",true},{"bakedBitmapUsed",false},{"nozzleCapsAreTwoDimensional",true},{"sharedBodyNotCloned",true},{"scale",app.design_scale}}.dump().c_str()));app.rebuild();return true;
}
}
