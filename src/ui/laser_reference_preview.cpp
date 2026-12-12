#include "laser_reference_preview.hpp"
#include "godot/app.hpp"
#include "laser_visuals.hpp"
#include "core/collision.hpp"
#include "core/ciws_geometry.hpp"
#include "core/presentation.hpp"
using namespace moonflight;
namespace godot {
namespace {
struct ScaleBounds {
    Vec2d min{1e100,1e100},max{-1e100,-1e100};
    void add(Vec2d q){min.x=std::min(min.x,q.x);min.y=std::min(min.y,q.y);max.x=std::max(max.x,q.x);max.y=std::max(max.y,q.y);}
    double width()const{return max.x-min.x;}
    double height()const{return max.y-min.y;}
    Vec2d center()const{return (min+max)*.5;}
};
ScaleBounds scale_bounds(const Catalog& catalog,const Json& parts){ScaleBounds result;for(const auto& p:parts)for(const auto& ring:part_extent_hull(catalog,p))for(auto q:ring)result.add(q);return result;}
Json scale_laser_inventory(const Catalog& catalog,const Json& part){
    const auto& d=catalog.definition(part);const Json* specification=nullptr;
    for(const auto& value:catalog.weapons.at("lasers"))if(text(value,"id")==text(d,"laserId")){specification=&value;break;}
    if(!specification)throw std::runtime_error("Scale fixture has no laser specification");const auto& spec=*specification;
    return {{"id",text(part,"id")},{"typeId",text(part,"typeId")},{"variant",text(d,"laserVariant")},{"expectedLinearScale",number(d,"laserScaleFromDev31")},{"relativeScaleFromDev33",number(d,"equipmentScaleFromDev33")},
        {"width",number(d,"width")},{"height",number(d,"height")},{"dryMassKg",number(d,"dryMassKg")},{"hp",number(d,"hp")},{"powerW",number(d,"powerW")},
        {"sourceElectricalPowerW",number(spec,"electricalPowerW")},{"opticalPowerW",number(spec,"opticalPowerW")},{"sourceWasteHeatW",number(spec,"electricalPowerW")-number(spec,"opticalPowerW")},
        {"apertureM",number(spec,"apertureM")},{"geometryApertureM",laser_aperture_radius(d)*2},{"servoPowerW",number(spec,"servoPowerW")},{"slewRadS",number(spec,"slewRadS")},
        {"angle",number(part,"angle")},{"laserAimAngle",number(part,"laserAimAngle")}};
}
void scale_preview_palette(MoonFlightApp& app,const char* type){
    app.set_meta("assembly_category",String("weapon"));app.set_meta("assembly_preview_type",String(type));app.set_meta("assembly_preview_mode",String("palette"));
    app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);app.preferences["showPartBoxes"]=false;
}
bool scale_overview(MoonFlightApp& app,const std::string& command){
    const std::vector<std::string> types={"laser-sphere-small","laser-sphere-large","laser-side","laser-side-medium","laser-side-large","crew-cabin-long"};
    Json parts=Json::array(),inventory=Json::array();std::vector<ScaleBounds> boxes;double row_width[2]={0,0},row_height[2]={0,0};const double gap=2.;
    for(size_t i=0;i<types.size();++i){auto p=app.catalog->default_part(types[i],"p-laser-scale-"+std::to_string(i));if(i==5){p["size"]={{"width",6.},{"height",3.2}};p["crewCount"]=4;}
        const auto box=scale_bounds(*app.catalog,Json::array({p}));boxes.push_back(box);const size_t row=i/3;row_width[row]+=box.width()+(i%3?gap:0);row_height[row]=std::max(row_height[row],box.height());parts.push_back(std::move(p));}
    const double span=std::max(row_width[0],row_width[1]),height=row_height[0]+gap+row_height[1];
    for(size_t row=0;row<2;++row){double cursor=-row_width[row]/2;const double cy=row==0?height/2-row_height[0]/2:-height/2+row_height[1]/2;
        for(size_t column=0;column<3;++column){const size_t i=row*3+column;auto& p=parts[i];p["x"]=cursor-boxes[i].min.x;p["y"]=cy-boxes[i].center().y;cursor+=boxes[i].width()+gap;
            if(i<5)inventory.push_back(scale_laser_inventory(*app.catalog,p));else inventory.push_back({{"id",text(p,"id")},{"typeId",types[i]},{"comparisonReference",true},{"width",6.},{"height",3.2}});}}
    app.editor->set_blueprint({{"name","激光尺寸 · 武器统一比例"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";app.message="";scale_preview_palette(app,"laser-sphere-small");
    app.design_scale=std::clamp(std::min(std::max(240.,double(app.get_size().x)-800.)/span,std::max(180.,double(app.get_size().y)-300.)/height),.5,1600.);app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"sameMetricScale",true},{"comparisonCabinM",{6.,3.2}},{"layoutRows",2},{"scale",app.design_scale},{"spanM",span},{"heightM",height},{"bakedBitmapUsed",false},{"noVisibleInfraredBeam",true}}.dump().c_str()));app.rebuild();return true;
}
bool weapon_overview(MoonFlightApp& app,const std::string& command){
    const std::vector<std::string> types={"gun-ciws-phalanx","gun-ciws-1130","gun-ciws-millennium","gun-ciws-kashtan","laser-sphere-small","laser-sphere-large","laser-side","laser-side-medium","laser-side-large","gun-railgun-sniper","vls-basic","vls-small","vls-large-side","crew-cabin-long"};
    constexpr size_t columns=4;const size_t rows=(types.size()+columns-1)/columns;const double gap=1.2;
    Json parts=Json::array(),inventory=Json::array();std::vector<ScaleBounds> boxes;std::vector<double> widths(rows,0),heights(rows,0);double physical_phalanx=0;
    for(size_t i=0;i<types.size();++i){auto p=app.catalog->default_part(types[i],"p-common-weapon-size-"+std::to_string(i));if(i+1==types.size()){p["size"]={{"width",6.},{"height",3.2}};p["crewCount"]=4;}
        const auto box=scale_bounds(*app.catalog,Json::array({p}));boxes.push_back(box);const size_t row=i/columns;widths[row]+=box.width()+(i%columns?gap:0);heights[row]=std::max(heights[row],box.height());parts.push_back(std::move(p));}
    double span=0,total_height=gap*(rows-1);for(size_t row=0;row<rows;++row){span=std::max(span,widths[row]);total_height+=heights[row];}
    double top=total_height/2;
    for(size_t row=0;row<rows;++row){double cursor=-widths[row]/2,cy=top-heights[row]/2;top-=heights[row]+gap;
        for(size_t column=0;column<columns&&row*columns+column<types.size();++column){const size_t i=row*columns+column;auto& p=parts[i];p["x"]=cursor-boxes[i].min.x;p["y"]=cy-boxes[i].center().y;cursor+=boxes[i].width()+gap;const auto& d=app.catalog->definition(p);
            Json item={{"id",text(p,"id")},{"typeId",types[i]},{"width",number(d,"width")},{"height",number(d,"height")},{"relativeScaleFromDev33",number(d,"equipmentScaleFromDev33")},{"currentCollisionBoundsWidthM",boxes[i].width()}};
            if(is_laser_definition(d))item=scale_laser_inventory(*app.catalog,p);
            if(is_ciws_definition(d)){const auto& g=ciws_geometry(d);item["visibleNeutralWidthM"]=g.bounds_max.x-g.bounds_min.x;item["actualMagazineWidthM"]=g.magazine_width;item["actualMagazineHeightM"]=g.magazine_height;if(text(d,"ciwsVariant")=="phalanx")physical_phalanx=g.bounds_max.x-g.bounds_min.x;}
            if(i+1==types.size())item["comparisonReference"]=true;inventory.push_back(std::move(item));}}
    app.editor->set_blueprint({{"name","武器尺寸 · Phalanx 3 m"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";app.message="";scale_preview_palette(app,"gun-ciws-phalanx");
    app.design_scale=std::clamp(std::min(std::max(240.,double(app.get_size().x)-800.)/span,std::max(180.,double(app.get_size().y)-300.)/total_height),.5,1600.);app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"sameMetricScale",true},{"weaponCount",types.size()-1},{"comparisonCabinM",{6.,3.2}},{"phalanxVisibleHorizontalLengthM",physical_phalanx},{"uniformScaleFromDev33",3./4.0264615384615388},{"sizeOverridesFromDev33",{{"laser-side",.5}}},{"scale",app.design_scale},{"spanM",span},{"heightM",total_height},{"bakedBitmapUsed",false},{"noVisibleInfraredBeam",true}}.dump().c_str()));app.rebuild();return true;
}
bool scale_defaults(MoonFlightApp& app,const std::string& command){
    std::vector<Json> designs;std::vector<ScaleBounds> boxes;double width=0,height=0;const double gap=8.;
    for(const auto& bp:app.catalog->presets){bool armed=false;for(const auto& p:bp["parts"])armed=armed||is_laser_definition(app.catalog->definition(p));if(!armed)continue;designs.push_back(bp);boxes.push_back(scale_bounds(*app.catalog,bp["parts"]));width=std::max(width,boxes.back().width());height+=boxes.back().height();}
    if(designs.size()!=3)throw std::runtime_error("Scale fixture expects three laser-equipped current defaults");height+=gap*(designs.size()-1);
    app.sim->reset(designs[0],false);app.sim->ships.clear();Json inventory=Json::array();double cursor=height/2;Vec2d player_offset;
    for(size_t i=0;i<designs.size();++i){Simulation sample(app.catalog.get());sample.reset(designs[i],false);auto ship=*sample.player();ship.id="ship-laser-scale-"+std::to_string(i);ship.faction="friendly";ship.ai=false;
        const auto cm=ship.stats.at("com");const Vec2d center{number(cm,"x"),number(cm,"y")},desired{0,cursor-boxes[i].height()/2},offset=desired-boxes[i].center()+center;cursor-=boxes[i].height()+gap;
        ship.state={offset.x/1000,1e9+offset.y/1000,0,0,0,0,0};if(i==0)player_offset=offset;
        Json lasers=Json::array();for(const auto& p:ship.parts)if(is_laser_definition(app.catalog->definition(p)))lasers.push_back(scale_laser_inventory(*app.catalog,p));
        const auto staffing=demand_budget(*app.catalog,ship.parts).at("staffing");inventory.push_back({{"id",ship.id},{"name",ship.name},{"components",app.catalog->components(ship.parts).size()},{"partCount",ship.parts.size()},{"massKg",number(ship.stats,"massKg")},{"staffing",staffing},{"lasers",lasers},{"boundsM",{{"width",boxes[i].width()},{"height",boxes[i].height()}}}});app.sim->ships.push_back(std::move(ship));}
    app.sim->player_id=app.sim->ships[0].id;app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.flight_drawer="";app.flight_part_id="";app.preferences["showPartBoxes"]=false;
    app.ship_scale=std::clamp(std::min(std::max(240.,double(app.get_size().x)-800.)/width,std::max(180.,double(app.get_size().y)-460.)/height),.2,1600.);app.camera={-player_offset.x,-player_offset.y};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"inventory",inventory},{"sameMetricScale",true},{"shipCount",designs.size()},{"scale",app.ship_scale},{"spanM",width},{"heightM",height},{"staticPausedPreview",true},{"bakedBitmapUsed",false},{"noVisibleInfraredBeam",true}}.dump().c_str()));app.rebuild();return true;
}
}
bool apply_laser_reference_preview(MoonFlightApp& app,const std::string& command){
    if(command=="fixture:weapon-size-dev34")return weapon_overview(app,command);
    if(command=="fixture:laser-scale-overview")return scale_overview(app,command);
    if(command=="fixture:laser-scale-defaults")return scale_defaults(app,command);
    const std::string reference="fixture:laser-reference-",optics="fixture:laser-optics-";
    const bool optical=command.rfind(optics,0)==0;
    if(!optical&&command.rfind(reference,0)!=0)return false;
    const auto variant=command.substr((optical?optics:reference).size());std::string type;
    for(const auto& item:app.catalog->parts.items())if(text(item.value(),"laserVariant")==variant){type=item.key();break;}
    if(type.empty())return false;
    auto sample=app.catalog->default_part(type,"p-laser-reference");const auto& base_def=app.catalog->definition(sample);const auto& shape=laser_geometry(base_def);
    const double rest=variant.rfind("sphere-",0)==0?PI/2:0.;
    const std::vector<double> poses=optical?std::vector<double>{rest,rest}:std::vector<double>{shape.min_angle,rest,shape.max_angle};
    struct Box {Vec2d min{1e100,1e100},max{-1e100,-1e100};};
    Json parts=Json::array(),inventory=Json::array();std::vector<Box> boxes;double total=0,tallest=0;
    for(size_t i=0;i<poses.size();++i){
        auto p=sample;p["id"]="p-laser-reference-"+std::to_string(i);p["laserAimAngle"]=poses[i];p["angle"]=0;p["mirrored"]=false;
        Box box;
        for(const auto& ring:laser_collision_geometry(base_def,poses[i]))for(auto q:ring){box.min.x=std::min(box.min.x,q.x);box.min.y=std::min(box.min.y,q.y);box.max.x=std::max(box.max.x,q.x);box.max.y=std::max(box.max.y,q.y);}
        boxes.push_back(box);total+=box.max.x-box.min.x;tallest=std::max(tallest,box.max.y-box.min.y);parts.push_back(std::move(p));
    }
    const double gap=std::max(.12,tallest*.09);total+=gap*(parts.size()-1);double cursor=-total/2;
    for(size_t i=0;i<parts.size();++i){
        auto& p=parts[i];p["x"]=cursor-boxes[i].min.x;p["y"]=-(boxes[i].min.y+boxes[i].max.y)/2;cursor+=boxes[i].max.x-boxes[i].min.x+gap;
        const auto outlet=laser_outlet(base_def,poses[i]);Json layer_counts=Json::array();size_t glass_vertices=0;
        for(auto layer:{LaserLayer::BaseRear,LaserLayer::Head,LaserLayer::Glass,LaserLayer::BaseFront}){const auto triangles=laser_visual_triangles(base_def,true,layer);layer_counts.push_back({{"layer",int(layer)},{"triangles",triangles.size()}});for(const auto& triangle:triangles)for(const auto& vertex:triangle)if(vertex.material==38||vertex.material==39)++glass_vertices;}
        inventory.push_back({{"id",text(p,"id")},{"variant",variant},{"angleDeg",poses[i]*180/PI},{"pivotLocalM",{{"x",shape.pivot.x},{"y",shape.pivot.y}}},{"outletLocalM",{{"x",outlet.x},{"y",outlet.y}}},{"apertureRadiusM",shape.aperture_radius},{"sourceLayerCount",4},{"layerTriangles",layer_counts},{"glassAndHighlightVertices",glass_vertices},{"referenceActive",optical&&i==1}});
    }
    const std::string title=text(base_def,"name")+(optical?" · 关闭 / 出光口状态微光（渲染验证）":" · 最低角 / 中位 / 最高角");
    app.editor->set_blueprint({{"name",title},{"rootId",parts[0]["id"]},{"parts",parts}});
    // These two static states exercise the actual renderer without claiming a
    // simulated energy balance. Combat fixtures verify the physical power path.
    if(optical)for(size_t i=0;i<app.editor->blueprint["parts"].size();++i)app.editor->blueprint["parts"][i]["lastLaserOpticalW"]=i==1?1.:0.;
    app.editor->selection=Json::array();app.page="assembly";app.message="";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("weapon"));app.set_meta("assembly_preview_type",String::utf8(type.c_str()));app.set_meta("assembly_preview_mode",String("palette"));app.set_meta("assembly_fit_pending",false);
    const double available_width=std::max(240.,double(app.get_size().x)-780.),available_height=std::max(160.,double(app.get_size().y)-280.);
    app.design_scale=std::clamp(std::min(available_width/std::max(.1,total),available_height/std::max(.1,tallest)),12.,1600.);app.design_pan={};
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"variant",variant},{"inventory",inventory},{"bakedBitmapUsed",false},{"layerOrder",{"BaseRear","Head","Glass","BaseFront"}},{"glassBlend","source-over Fresnel alpha"},{"layerTransformsUsePhysicalPivot",true},{"noAngleMeshCache",true},{"powerStateSource",optical?"render-only static aperture comparison":"off"},{"noVisibleInfraredBeam",true},{"scale",app.design_scale}}.dump().c_str()));app.rebuild();return true;
}
}
