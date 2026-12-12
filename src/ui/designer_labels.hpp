#pragma once
#include "core/packages.hpp"
#include <map>
namespace godot {
inline std::string designer_label(const std::string& key){
    static const std::map<std::string,std::string> names={
        {"color","颜色"},{"colorA","颜色 A"},{"colorB","颜色 B"},{"vector","坐标 / 向量"},{"value","数值"},{"shader","表面"},{"surface","表面"},
        {"factor","混合系数"},{"roughness","粗糙度"},{"vignette","边缘暗化"},{"height","高度"},{"relief","浮雕强度"},{"strength","强度"},
        {"scale","纹理频率"},{"scaleM","平铺尺寸 / m"},{"scaleX","横向缩放"},{"scaleY","纵向缩放"},{"detail","细节层数"},{"seed","随机种子"},
        {"angle","角度 / °"},{"rotationDeg","旋转 / °"},{"distortion","扭曲"},{"mortar","砖缝宽度"},{"offset","错行偏移"},{"radial","径向渐变"},{"contrast","对比度"},
        {"locationX","横向偏移"},{"locationY","纵向偏移"},{"x","X 分量"},{"y","Y 分量"},{"z","Z 分量"},{"a","数值 A"},{"b","数值 B"},
        {"operation","运算方式"},{"multiply","相乘"},{"add","相加"},{"subtract","相减"},{"maximum","取最大值"},
        {"extension","图像边界"},{"repeat","重复平铺"},{"clip","裁切范围外透明"}
    };
    auto it=names.find(key);return it==names.end()?key:it->second;
}
inline const moonflight::Json& designer_insert_node_types(){
    static const auto definitions=moonflight::material_node_types();return definitions;
}
inline const moonflight::Json& designer_display_node_types(){
    return designer_insert_node_types();
}
inline std::string designer_node_title(const std::string& type){
    if(type=="principled")return "表面着色";
    const auto& defs=designer_display_node_types();return defs.contains(type)?moonflight::text(defs[type],"name",type):type;
}
}
