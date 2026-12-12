#pragma once
#include "core/common.hpp"
#include <array>
#include <cstring>

namespace moonflight::visual {
// Cosmetic identity is retained by the saved fragment. It never consumes the
// simulation's RNG and deliberately excludes age, temperature and live pose.
inline uint32_t fragment_variation_seed(const Json& piece){
    uint32_t seed=2166136261u;
    auto byte=[&](unsigned char value){seed=(seed^value)*16777619u;};
    for(const auto* field:{"ownerId","sourcePartId","sourceTypeId","id"}){
        const auto value=text(piece,field);for(unsigned char c:value)byte(c);byte(0xff);
    }
    const double birth=number(piece,"bornTimeS");uint64_t bits=0;std::memcpy(&bits,&birth,sizeof(bits));
    for(int shift=0;shift<64;shift+=8)byte(static_cast<unsigned char>(bits>>shift));
    return seed;
}
inline double fragment_noise(uint32_t value){value^=value>>16;value*=0x7feb352du;value^=value>>15;value*=0x846ca68bu;value^=value>>16;return double(value)/4294967296.;}
enum class FractureStyle {metal,brittle,laminate};
inline FractureStyle fracture_style(std::string_view material){
    if(material=="ceramic"||material=="sic"||material=="silicon")return FractureStyle::brittle;
    if(material.find("carbon")!=std::string_view::npos||material=="composite"||material=="polymer"||material=="hdpe"||material=="graphite-copper"||material=="graphene-tube")return FractureStyle::laminate;
    return FractureStyle::metal;
}
inline FractureStyle fracture_style(const Json& part,const Json& definition,const Json& materials){
    auto id=text(part,"plateMaterialId",text(part,"materialId"));
    const auto armor=part.find("armor");if(armor!=part.end()&&armor->is_array()&&!armor->empty())id=text(armor->back(),"materialId",id);
    const auto material=materials.find(id);if(material!=materials.end())return fracture_style(text(*material,"family"));
    const auto finish=text(part,"tankMaterial",text(part,"crewFinish",text(part,"radiatorMaterialId",text(definition,"radiatorMaterialId"))));
    if(!finish.empty())return fracture_style(finish);
    return number(definition,"peakPowerW")>0?FractureStyle::brittle:FractureStyle::metal;
}
struct FractureFacet {std::array<Vec2d,4> points;bool bright=false;};
inline std::vector<FractureFacet> fragment_fracture_facets(const std::vector<Vec2d>& polygon,uint32_t seed,FractureStyle style){
    std::vector<FractureFacet> result;if(polygon.size()<3||polygon.size()>128)return result;
    Vec2d center{};for(auto q:polygon){if(!std::isfinite(q.x)||!std::isfinite(q.y))return {};center=center+q;}center=center/double(polygon.size());
    const size_t count=std::min(polygon.size(),size_t(2+int(fragment_noise(seed+3)*3)));
    const size_t start=size_t(fragment_noise(seed+5)*polygon.size());result.reserve(count);
    for(size_t i=0;i<count;++i){const uint32_t key=seed+uint32_t(i)*747796405u;
        const size_t edge=(start+i*polygon.size()/count)%polygon.size();const auto a=polygon[edge],b=polygon[(edge+1)%polygon.size()];
        const double low=.04+.26*fragment_noise(key+7),high=.68+.28*fragment_noise(key+11);
        const auto u=a+(b-a)*low,v=a+(b-a)*high;
        const double width=style==FractureStyle::brittle?.10:style==FractureStyle::laminate?.035:.065;
        const double du=width*(.55+fragment_noise(key+13)),dv=width*(.55+fragment_noise(key+17));
        result.push_back({{u,v,v+(center-v)*dv,u+(center-u)*du},fragment_noise(key+19)>.48});
    }
    return result;
}
struct FractureChip {
    std::array<Vec2d,7> polygon{};int vertices=0;
    double radius_m=0,angle=0,spin=0,launch_s=0,lifetime_s=0,edge_fraction=0,edge_pick=0;
    Vec2d velocity_ms;
};
struct FractureBurst {std::array<FractureChip,6> chips;int count=0;};
inline FractureBurst fragment_fracture_burst(uint32_t seed,double radius,FractureStyle style){
    FractureBurst out;if(!std::isfinite(radius)||radius<=0)return out;
    out.count=2+int(fragment_noise(seed+23)*5);
    for(int i=0;i<out.count;++i){auto& chip=out.chips[size_t(i)];const uint32_t key=seed+uint32_t(i)*961748941u;
        chip.vertices=3+int(fragment_noise(key+29)*5);chip.radius_m=std::clamp(radius*(.025+.075*fragment_noise(key+31)),.003,.12);
        chip.angle=2*PI*fragment_noise(key+37);chip.spin=(fragment_noise(key+41)-.5)*75;
        chip.launch_s=.055*fragment_noise(key+43);chip.lifetime_s=.20+.45*fragment_noise(key+47);
        chip.edge_pick=fragment_noise(key+53);chip.edge_fraction=.12+.76*fragment_noise(key+59);
        const double speed=(.6+fragment_noise(key+61)*5.5)*std::clamp(std::sqrt(radius),.25,1.5),direction=2*PI*fragment_noise(key+67);
        chip.velocity_ms={std::cos(direction)*speed,std::sin(direction)*speed};
        const double aspect=style==FractureStyle::laminate?.18+.30*fragment_noise(key+71):style==FractureStyle::metal?.38+.55*fragment_noise(key+71):.68;
        for(int j=0;j<chip.vertices;++j){const double a=2*PI*(j+.14*(fragment_noise(key+uint32_t(j)*17+73)-.5))/chip.vertices,r=.58+.42*fragment_noise(key+uint32_t(j)*31+79);chip.polygon[size_t(j)]={std::cos(a)*r,std::sin(a)*r*aspect};}
    }
    return out;
}
struct FractureChipSample {Vec2d offset_m;double angle=0,opacity=0;bool visible=false;};
inline FractureChipSample sample_fracture_chip(const FractureChip& chip,double age){
    FractureChipSample out;if(!std::isfinite(age)||age<chip.launch_s||chip.lifetime_s<=0)return out;
    const double elapsed=age-chip.launch_s;if(elapsed>=chip.lifetime_s)return out;
    out.offset_m=chip.velocity_ms*elapsed;out.angle=chip.angle+chip.spin*elapsed;
    out.opacity=std::pow(1-elapsed/chip.lifetime_s,1.35)*std::min(1.,elapsed/.012);out.visible=out.opacity>.002;return out;
}
}
