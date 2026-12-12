#include "crew_model.hpp"
#include "tank_materials.hpp"
#include <stdexcept>

namespace moonflight {
namespace {
void dimensions(double width,double height){
    if(!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0)throw std::invalid_argument("Invalid crew cabin dimensions");
}
double setting(const Json& base,const char* key,double fallback,double minimum,double maximum){
    const double value=number(base,key,fallback);
    if(!std::isfinite(value)||value<minimum||value>maximum)throw std::invalid_argument(std::string("Invalid habitation setting: ")+key);
    return value;
}
}
double crew_volume_m3(double width,double height){
    dimensions(width,height);
    const double cap=std::min(width*.22,height*.35),radius=height/2;
    const double result=PI*radius*radius*(width-2*cap+4*cap/3);
    if(!std::isfinite(result))throw std::invalid_argument("Crew cabin volume exceeds finite range");return result;
}
double crew_surface_area_m2(double width,double height){
    dimensions(width,height);const double cap=std::min(width*.22,height*.35),radius=height/2,ratio=cap/radius;
    // The two end halves together form an oblate spheroid. This is the area
    // of the same capsule profile used by crew_volume_m3 and its 2D outline.
    const double eccentricity=std::sqrt(std::max(0.,1-ratio*ratio));
    const double spheroid=2*PI*radius*radius*(1+(eccentricity<1e-8?1:ratio*ratio*std::atanh(std::min(eccentricity,1-1e-15))/eccentricity));
    const double result=2*PI*radius*(width-2*cap)+spheroid;
    if(!std::isfinite(result))throw std::invalid_argument("Crew cabin surface exceeds finite range");return result;
}
CrewHabitation crew_habitation(const Json& base,double width,double height){
    CrewHabitation out;out.gross_volume_m3=crew_volume_m3(width,height);
    const double liner=setting(base,"crewLinerM",.12,0,10),usable_fraction=setting(base,"crewUsableFraction",.55,.01,1),fixed_equipment=setting(base,"crewFixedEquipmentM3",1.5,0,10000);
    out.volume_per_person_m3=setting(base,"crewSpacePerPersonM3",4,.1,1000);
    out.internal_length_m=std::max(0.,width-2*liner);out.internal_diameter_m=std::max(0.,height-2*liner);
    if(out.internal_length_m>0&&out.internal_diameter_m>0)out.pressurized_volume_m3=crew_volume_m3(out.internal_length_m,out.internal_diameter_m);
    out.usable_volume_m3=std::max(0.,out.pressurized_volume_m3*usable_fraction-fixed_equipment);
    out.equipment_volume_m3=out.pressurized_volume_m3-out.usable_volume_m3;
    out.adult_access=out.internal_length_m>=setting(base,"crewMinInteriorLengthM",2.1,.1,100)&&out.internal_diameter_m>=setting(base,"crewMinInteriorDiameterM",1.8,.1,100);
    if(out.adult_access)out.capacity=int(std::clamp(std::floor(out.usable_volume_m3/out.volume_per_person_m3+1e-9),0.,10000000.));
    return out;
}
int crew_capacity(const Json& base,double width,double height){return crew_habitation(base,width,height).capacity;}
double crew_dry_mass_kg(const Json& base,double width,double height){
    const auto actual=crew_habitation(base,width,height),reference=crew_habitation(base,number(base,"width"),number(base,"height"));
    const double baseline=setting(base,"dryMassKg",0,0,1e12),fixed=std::min(baseline,setting(base,"crewFixedEquipmentKg",500,0,1e12));
    const double shell_share=setting(base,"crewShellMassFraction",.6,0,1),variable=baseline-fixed;
    const double reference_area=crew_surface_area_m2(number(base,"width"),number(base,"height"));
    const double equipment_volume=setting(base,"crewFixedEquipmentM3",1.5,0,10000),available_for_fixed=actual.pressurized_volume_m3*setting(base,"crewUsableFraction",.55,.01,1),fixed_fit=equipment_volume>0?std::clamp(available_for_fixed/equipment_volume,0.,1.):1.;
    const double pressure_scale=reference.pressurized_volume_m3>0?actual.pressurized_volume_m3/reference.pressurized_volume_m3:0;
    return fixed*fixed_fit+variable*shell_share*crew_surface_area_m2(width,height)/reference_area+variable*(1-shell_share)*pressure_scale;
}
bool crew_has_frame(const Json& part){
    if(part.contains("crewFrame"))return flag(part,"crewFrame");
    return (part.contains("armor")&&part["armor"].is_array()&&!part["armor"].empty())||!text(part,"tankGroupId").empty();
}
double crew_frame_offset(double width,double height){return tank_frame_offset(width,height);}
double crew_frame_mass(double width,double height,double density){return tank_frame_mass(width,height,density);}
}
