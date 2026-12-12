#pragma once
#include "godot/app.hpp"
#include <set>
#include <stdexcept>

namespace godot {
inline std::string designer_material_scope(MoonFlightApp* app){
    std::set<std::string> scopes;
    for(const auto& shape:app->designer->project["shapes"])
        if(std::find(app->designer->selection.begin(),app->designer->selection.end(),shape["id"])!=app->designer->selection.end())
            scopes.insert(moonflight::text(shape,"groupId").empty()?"shape:"+moonflight::text(shape,"id"):"group:"+moonflight::text(shape,"groupId"));
    return scopes.size()==1?*scopes.begin():"";
}
inline moonflight::Json designer_material_units(MoonFlightApp* app){
    moonflight::Json units=moonflight::Json::array();std::set<std::string> seen;
    for(const auto& shape:app->designer->project["shapes"]){
        auto group=moonflight::text(shape,"groupId");auto id=group.empty()?"shape:"+moonflight::text(shape,"id"):"group:"+group;
        if(!seen.insert(id).second)continue;std::string name=moonflight::text(shape,"name");
        if(!group.empty())for(const auto& g:app->designer->project["groups"])if(moonflight::text(g,"id")==group)name=moonflight::text(g,"name");
        units.push_back({{"id",id},{"name",(group.empty()?"块 · ":"组合 · ")+name},{"materialId",shape["materialId"]}});
    }return units;
}
inline std::string designer_material_binding_scope(MoonFlightApp* app){auto scope=designer_material_scope(app);if(!scope.empty())return scope;if(!app->designer->selection.empty())return "";return "material:"+std::string(String(app->get_meta("designer_material",String::utf8(moonflight::text(app->designer->project,"materialId").c_str()))).utf8().get_data());}
// Synchronize only at selection/route/history boundaries. Editing a material
// never changes which unit the user selected.
inline void designer_sync_material_selection(MoonFlightApp* app){
    if(!app||!app->designer)return;auto scope=designer_material_scope(app);std::string desired;
    if(!scope.empty())for(const auto& unit:designer_material_units(app))if(moonflight::text(unit,"id")==scope){desired=moonflight::text(unit,"materialId");break;}
    const auto old_material=std::string(String(app->get_meta("designer_material",String())).utf8().get_data());
    if(desired.empty()&&app->designer->selection.empty())for(const auto& material:app->designer->project["materials"])if(moonflight::text(material,"id")==old_material){desired=old_material;break;}
    if(desired.empty())desired=moonflight::text(app->designer->project,"materialId");
    const auto old_scope=std::string(String(app->get_meta("designer_material_selection_scope",String())).utf8().get_data());
    if(old_material!=desired||old_scope!=scope)app->set_meta("designer_link_from",String());
    app->set_meta("designer_material",String::utf8(desired.c_str()));app->set_meta("designer_material_selection_scope",String::utf8(scope.c_str()));
    const auto selected_node=std::string(String(app->get_meta("designer_node",String())).utf8().get_data());
    for(const auto& material:app->designer->project["materials"])if(moonflight::text(material,"id")==desired){bool found=false;std::string fallback;for(const auto& node:material["graph"]["nodes"]){if(fallback.empty()||moonflight::text(node,"type")=="output")fallback=moonflight::text(node,"id");found=found||moonflight::text(node,"id")==selected_node;}if(!found)app->set_meta("designer_node",String::utf8(fallback.c_str()));break;}
}
inline std::string designer_material_edit_error(MoonFlightApp* app,bool needs_copy=true){
    if(!app||!app->designer)return "请先创建零件";if(moonflight::text(app->designer->project,"partType")=="plume")return "独立尾焰不编辑实体材质；请新建其他类型来制作图形或材质节点";auto scope=designer_material_scope(app);if(scope.empty()){
        if(!app->designer->selection.empty())return "当前选中多个独立对象，请选一个块/组合，或取消选择后编辑全局材质";
        auto displayed=std::string(String(app->get_meta("designer_material",String::utf8(moonflight::text(app->designer->project,"materialId").c_str()))).utf8().get_data());bool found=false;for(const auto& material:app->designer->project["materials"])found=found||moonflight::text(material,"id")==displayed;if(!found)return "当前材质已经不存在，请在材质列表重新选择";
        for(const auto& shape:app->designer->project["shapes"])if(moonflight::text(shape,"materialId")==displayed&&moonflight::flag(shape,"locked"))return "此全局材质被锁定图层使用；请先解除锁定，或选择可编辑对象后单独修改";
        return "";
    }
    std::string material;bool exists=false;for(const auto& shape:app->designer->project["shapes"])if(scope=="shape:"+moonflight::text(shape,"id")||scope=="group:"+moonflight::text(shape,"groupId")){exists=true;if(moonflight::flag(shape,"locked"))return "当前材质对象包含锁定图层，请先解除锁定";material=moonflight::text(shape,"materialId");}
    if(!exists)return "当前材质对象已经不存在，请重新选择";
    if(needs_copy&&app->designer->project["materials"].size()>=16)for(const auto& shape:app->designer->project["shapes"])if(scope!="shape:"+moonflight::text(shape,"id")&&scope!="group:"+moonflight::text(shape,"groupId")&&moonflight::text(shape,"materialId")==material)return "材质已达 16 个；当前材质与其他对象共享，请先删除不用的材质";
    return "";
}
inline moonflight::Json designer_material_execute(MoonFlightApp* app,std::string command,moonflight::Json args){
    auto error=designer_material_edit_error(app,command!="delete_material");if(!error.empty())throw std::runtime_error(error);auto scope=designer_material_scope(app);if(!scope.empty())args["scope"]=scope;else args.erase("scope");
    std::string target_material;for(const auto& unit:designer_material_units(app))if(moonflight::text(unit,"id")==scope){target_material=moonflight::text(unit,"materialId");break;}
    auto displayed=std::string(String(app->get_meta("designer_material",String())).utf8().get_data());
    if(scope.empty()){target_material=displayed;if(command=="set_material"||command=="delete_material")args["id"]=displayed;else if(command!="add_material")args["materialId"]=displayed;}
    if(command!="add_material"&&displayed!=target_material)throw std::runtime_error("当前显示材质与选中对象不同，请重新选择该对象后编辑");
    // A drag that returned to its starting position must not detach a shared
    // material or consume an Undo entry.
    if(command=="node_set"&&args.contains("values")&&args["values"].is_object()&&!args["values"].empty()){
        bool layout_only=true;for(const auto& value:args["values"].items())layout_only=layout_only&&(value.key()=="x"||value.key()=="y");
        if(layout_only)for(const auto& material:app->designer->project["materials"])if(moonflight::text(material,"id")==target_material)for(const auto& node:material["graph"]["nodes"])if(node["id"]==args.value("id",moonflight::Json())){bool unchanged=true;for(const auto& value:args["values"].items())unchanged=unchanged&&value.value().is_number()&&std::abs(moonflight::number(node,value.key())-value.value().get<double>())<1e-9;if(unchanged)return {{"materialId",target_material},{"unchanged",true}};}
    }
    auto operation=command;auto result=app->designer->execute(std::move(command),args);if(scope.empty()&&!result.contains("materialId"))result["materialId"]=operation=="add_material"?moonflight::text(result,"id"):operation=="delete_material"?moonflight::text(app->designer->project,"materialId"):target_material;auto material=moonflight::text(result,"materialId");if(!material.empty())app->set_meta("designer_material",String::utf8(material.c_str()));return result;
}
}
