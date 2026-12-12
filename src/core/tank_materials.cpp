#include "tank_materials.hpp"
#include <stdexcept>

namespace moonflight {
const Json& tank_material_options(){
    static const Json options=Json::array({
        {{"id","white"},{"name","普通罐体"},{"protectionMaterialId",""},{"protectionMm",0}},
        {{"id","orange"},{"name","橙色罐体"},{"protectionMaterialId",""},{"protectionMm",0}},
        {{"id","metal"},{"name","金属罐体"},{"protectionMaterialId",""},{"protectionMm",0}},
        {{"id","aluminum-foil"},{"name","铝箔油箱"},{"protectionMaterialId",""},{"protectionMm",0}},
        {{"id","gold-foil"},{"name","金箔油箱"},{"protectionMaterialId",""},{"protectionMm",0}},
        {{"id","carbon-fiber"},{"name","碳纤维加固油箱"},{"protectionMaterialId","MAT-046"},{"protectionMm",5}},
        {{"id","sic"},{"name","SiC 加固油箱"},{"protectionMaterialId","MAT-054"},{"protectionMm",5}},
        {{"id","aluminum-reinforced"},{"name","铝合金加固油箱"},{"protectionMaterialId","M-02"},{"protectionMm",5}},
        {{"id","hdpe"},{"name","高密度聚乙烯加固油箱"},{"protectionMaterialId","MAT-073"},{"protectionMm",5}}
    });return options;
}
const Json& tank_material_spec(const std::string& id){for(const auto& option:tank_material_options())if(text(option,"id")==id)return option;throw std::invalid_argument("未知油箱材质");}
std::string tank_material_id(const Json& part,const std::string& fallback){return text(part,"tankMaterial",text(part,"crewFinish",text(part,"tankFinish",fallback)));}
bool tank_has_frame(const Json& part){if(part.contains("tankFrame"))return flag(part,"tankFrame");return (part.contains("armor")&&part["armor"].is_array()&&!part["armor"].empty())||!text(part,"tankGroupId").empty();}
double tank_frame_offset(double width,double height){return std::clamp(std::min(width,height)*.025,.008,.04);}
double tank_frame_mass(double width,double height,double density){
    double radius=tank_frame_offset(width,height)/2,wall=std::clamp(radius*.2,.001,.002),inner=std::max(0.,radius-wall);
    // Four longitudinal rails and four square hoops, matching the rendered cage.
    return PI*(radius*radius-inner*inner)*(4*width+16*height)*density;
}
double tank_body_protection_mass(const Json& definition,const Json& material,double thickness_mm){
    double width=number(definition,"width"),height=number(definition,"height"),t=thickness_mm/1000;
    if(!(width>0&&height>0&&t>0))return 0;
    double volume;
    if(text(definition,"shape")=="capsule"){
        double cap=text(definition,"category")=="crew"?std::min(width*.22,height*.35):std::min(height*.28,width*.45),length=width-2*cap,radius=height/2;
        volume=length*PI*((radius+t)*(radius+t)-radius*radius);
    }else volume=(width+2*t)*(height+2*t)-width*height;
    return volume*number(material,"densityKgM3");
}
}
