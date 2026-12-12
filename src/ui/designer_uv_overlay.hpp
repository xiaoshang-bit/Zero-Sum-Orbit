#pragma once
#include "godot/app.hpp"
#include "core/packages.hpp"
#include <functional>
#include <set>

namespace godot {
// The mesh uses (world_position - block_or_group_center) / material_scale.
// Keep the overlay in exactly that coordinate space, including polygon holes.
inline moonflight::Json designer_material_uv_rings(MoonFlightApp* app){
    using namespace moonflight;
    Json result=Json::array();if(!app||!app->designer)return result;
    const auto& project=app->designer->project;
    auto material=std::string(String(app->get_meta("designer_material",String::utf8(text(project,"materialId").c_str()))).utf8().get_data());
    double scale=1;for(const auto& m:project["materials"])if(text(m,"id")==material){const auto& graph=m["graph"];std::string surface;for(const auto& output:graph["nodes"])if(text(output,"type")=="output")for(const auto& link:graph["links"])if(link["to"]==output["id"]&&text(link,"input")=="surface")surface=text(link,"from");for(const auto& node:graph["nodes"])if(text(node,"id")==surface&&text(node,"type")=="principled")scale=number(node.value("params",Json::object()),"scaleM",1);break;}
    std::set<std::string> selected,groups;for(const auto& shape:project["shapes"])if(std::find(app->designer->selection.begin(),app->designer->selection.end(),shape["id"])!=app->designer->selection.end()){selected.insert(text(shape,"id"));if(!text(shape,"groupId").empty())groups.insert(text(shape,"groupId"));}
    for(const auto& shape:project["shapes"]){
        if(!flag(shape,"visible")||text(shape,"kind")=="line"||text(shape,"materialId")!=material)continue;
        auto group=text(shape,"groupId");if(!selected.empty()&&!selected.count(text(shape,"id"))&&!groups.count(group))continue;
        auto rings=shape_rings(shape),surface=rings;
        if(!group.empty()){surface=Json::array();for(const auto& sibling:project["shapes"])if(text(sibling,"groupId")==group&&flag(sibling,"visible")&&text(sibling,"kind")!="line")for(const auto& ring:shape_rings(sibling))surface.push_back(ring);}
        auto bounds=rings_bounds(surface);double cx=number(bounds,"x")+number(bounds,"width")/2,cy=number(bounds,"y")+number(bounds,"height")/2;
        for(auto ring:rings){for(auto& point:ring){point["x"]=(number(point,"x")-cx)/std::max(.02,scale);point["y"]=(number(point,"y")-cy)/std::max(.02,scale);}result.push_back(std::move(ring));}
    }
    return result;
}
inline bool fit_designer_material_uv(MoonFlightApp* app,const String& context){
    using namespace moonflight;
    if(context!="designer_material_preview"||!app||!app->screen)return false;
    auto rings=designer_material_uv_rings(app);if(rings.empty())return false;auto bounds=rings_bounds(rings);
    double zoom=128;bool found=false;
    std::function<void(Node*)> visit=[&](Node* root){if(auto* view=Object::cast_to<MoonFlightCanvas>(root))if(view->context==context){auto size=view->get_size();if(size.x>8&&size.y>8){double tile=std::min(size.x,size.y);zoom=std::min(zoom,.82*std::min(size.x/std::max(.01,number(bounds,"width")),size.y/std::max(.01,number(bounds,"height")))/tile);found=true;}}for(int i=0;i<root->get_child_count();++i)visit(root->get_child(i));};visit(app->screen);if(!found)return false;
    app->set_meta(context+String("_uv_center"),Vector2(float(number(bounds,"x")+number(bounds,"width")/2),float(number(bounds,"y")+number(bounds,"height")/2)));
    app->set_meta(context+String("_uv_mode"),true);app->set_meta(context+String("_zoom"),std::clamp(zoom,.02,128.));app->set_meta(context+String("_pan"),Vector2());return true;
}
}
