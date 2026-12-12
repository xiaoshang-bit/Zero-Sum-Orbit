#include "panel_root_preview.hpp"
#include "godot/app.hpp"
#include "core/panels.hpp"
using namespace moonflight;
namespace godot {
bool apply_panel_root_preview(MoonFlightApp& app,const std::string& command){
    if(command!="fixture:dev25-panel-roots")return false;
    Json parts=Json::array(),inventory=Json::array();
    const char* names[]={"默认 3×2 m","放大 6×4 m","向外增加为 3 片","旋转与上下镜像"};
    for(int row=0;row<2;++row)for(int column=0;column<4;++column){
        auto p=app.catalog->default_part(row==0?"solar-panel":"radiator-panel","p-root-view-"+std::to_string(row)+"-"+std::to_string(column));
        p["size"]={{"width",column==1?6.:3.},{"height",column==1?4.:2.}};p["panelCount"]=column==2?3:column==3?2:1;p["panelRootSign"]=(row==0?-1.:1.)*(column==3?-1.:1.);p["angle"]=column==3?.32:0.;p["mirrored"]=column==3;
        if(row==1)p["radiatorMaterialId"]=column==3?"graphite-copper":"nb-zr";
        const Vec2d root{-11.+column*7.3,row==0?1.2:-1.2};const auto d=app.catalog->definition(p);auto offset=rotate({0,panel_root_sign(p)*number(d,"designSpanHeight")/2*(flag(p,"mirrored")?-1.:1.)},number(p,"angle"));p["x"]=root.x-offset.x;p["y"]=root.y-offset.y;
        const auto first=panel_material_position(p,d,{0,panel_root_sign(p)*number(d,"height")/2},panel_root_sign(p));const auto offset_sample=panel_material_position(p,d,{.2,panel_root_sign(p)*(number(d,"height")/2-.4)},panel_root_sign(p));
        inventory.push_back({{"id",text(p,"id")},{"row",row==0?"solar":"radiator"},{"column",column},{"label",names[column]},{"sizeM",p["size"]},{"leaves",number(p,"panelCount")},{"angle",number(p,"angle")},{"mirrored",flag(p,"mirrored")},{"rootSign",panel_root_sign(p)},{"rootWorldM",{{"x",root.x},{"y",root.y}}},{"rootTextureMetres",{{"x",first.x},{"y",first.y}}},{"offsetTextureMetres",{{"x",offset_sample.x},{"y",offset_sample.y}}},{"referenceImageSpanM",2.},{"rootMetalSparM",.075}});parts.push_back(p);
    }
    app.editor->set_blueprint({{"name","板根与纹理：默认 / 放大 / 增片 / 旋转镜像"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->select("p-root-view-0-0");app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("thermal"));app.set_meta("assembly_fit_pending",false);app.design_scale=39;app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"fixedPhysicalReferenceM",2.},{"rootRelativePhase",true},{"rootSpars",true},{"independentDesignExamples",true},{"copperTubeGapsRemainTransparent",true},{"thermalEmissionUsesSameMetreMap",true}}.dump().c_str()));app.rebuild();return true;
}
}
