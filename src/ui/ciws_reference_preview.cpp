#include "ciws_reference_preview.hpp"
#include "godot/app.hpp"
#include "core/ciws_geometry.hpp"
using namespace moonflight;
namespace godot {
bool apply_ciws_reference_preview(MoonFlightApp& app,const std::string& command){
    const auto marker=command.find("ciws-reference-");if(command.rfind("fixture:",0)!=0||marker==std::string::npos)return false;const auto variant=command.substr(marker+15);std::string type;
    for(auto it=app.catalog->parts.begin();it!=app.catalog->parts.end();++it)if(text(it.value(),"ciwsVariant")==variant){type=it.key();break;}if(type.empty())return false;
    Json parts=Json::array(),inventory=Json::array();double total=0,tallest=0;struct Box {Vec2d min,max;};std::vector<Box> boxes;
    auto base=app.catalog->default_part(type,"p-ciws-reference");const auto& initial=app.catalog->definition(base);const auto& shape=ciws_geometry(initial);const std::array<double,3> poses{shape.min_angle,0,shape.max_angle};
    for(size_t i=0;i<poses.size();++i){auto p=base;p["id"]="p-ciws-reference-"+std::to_string(i);p["gunAimAngle"]=poses[i];p["angle"]=0;p["mirroredY"]=false;const auto& d=app.catalog->definition(p);const auto& g=ciws_geometry(d);Box box{{1e100,1e100},{-1e100,-1e100}};for(const auto& ring:ciws_collision_geometry(d,poses[i]))for(auto q:ring){box.min.x=std::min(box.min.x,q.x);box.min.y=std::min(box.min.y,q.y);box.max.x=std::max(box.max.x,q.x);box.max.y=std::max(box.max.y,q.y);}boxes.push_back(box);total+=box.max.x-box.min.x;tallest=std::max(tallest,box.max.y-box.min.y);parts.push_back(std::move(p));}
    const double gap=std::max(.15,tallest*.065);total+=gap*2;double cursor=-total/2;
    for(size_t i=0;i<parts.size();++i){auto& p=parts[i];const auto& d=app.catalog->definition(p);const auto& g=ciws_geometry(d);p["x"]=cursor-boxes[i].min.x;p["y"]=-(boxes[i].min.y+boxes[i].max.y)/2;cursor+=boxes[i].max.x-boxes[i].min.x+gap;const auto muzzle=ciws_muzzle(d,poses[i]),mag=ciws_magazine_center(d);
        inventory.push_back({{"id",text(p,"id")},{"variant",variant},{"angleDeg",poses[i]*180/PI},{"pivotLocalM",{{"x",g.pivot.x},{"y",g.pivot.y}}},{"muzzleLocalM",{{"x",muzzle.x},{"y",muzzle.y}}},{"magazineCenterLocalM",{{"x",mag.x},{"y",mag.y}}},{"magazineScale",ciws_magazine_scale(d)},{"fixedCollisionPieces",g.fixed_collision.size()},{"movingCollisionPieces",g.moving_collision.size()},{"sourceLayerCount",4},{"fasteners",g.fasteners.size()},{"paintedPatches",g.patches.size()},{"pipeAndTrussRuns",g.tubes.size()}});
    }
    app.editor->set_blueprint({{"name",text(app.catalog->parts.at(type),"name")+" · 最低角 / 水平 / 最高角"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("weapons"));app.set_meta("assembly_fit_pending",false);
    const double available_width=std::max(240.,double(app.get_size().x)-780.),available_height=std::max(160.,double(app.get_size().y)-280.);app.design_scale=std::clamp(std::min(available_width/std::max(.1,total),available_height/std::max(.1,tallest)),12.,900.);app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"variant",variant},{"inventory",inventory},{"bakedBitmapUsed",false},{"layerTransformsUsePhysicalPivot",true},{"noAngleMeshCache",true},{"scale",app.design_scale}}.dump().c_str()));app.rebuild();return true;
}
}
