#pragma once
#include "core/armor_frame.hpp"
#include "core/truss_geometry.hpp"
#include "frame_visual_geometry.hpp"

namespace godot {
inline bool has_venting_wreck(const moonflight::Json& parts){
    for(const auto& p:parts)if(moonflight::flag(p,"cppArmorWreck")&&
        (moonflight::number(p,"leakKgS")>0||moonflight::number(p,"pressureKPa")>0))return true;
    return false;
}
inline bool has_visible_armor(const moonflight::Json& parts){
    for(const auto& part:parts)if(moonflight::frame_has_cladding(part))return true;
    return false;
}
// Stable order within a layer. Only keep pointers: changing blueprint order
// would affect the editor, caches, save files and simulation.
struct ShipLayers {
    using Part=moonflight::Json;
    std::vector<const Part*> front;
    explicit ShipLayers(const Part& parts){
        std::vector<const Part*> armor,steel;
        front.reserve(parts.size());
        for(const auto& part:parts){
            if(moonflight::is_truss(part))steel.push_back(&part);
            else if(moonflight::is_armor_frame(part))armor.push_back(&part);
            else front.push_back(&part);
        }
        front.insert(front.end(),armor.begin(),armor.end());
        front.insert(front.end(),steel.begin(),steel.end());
    }
    // Use real member silhouettes. A gap should expose the hardware below.
    template<class Hit>
    std::string pick(Hit contains)const{
        for(auto it=front.rbegin();it!=front.rend();++it)
            if(contains(**it))return moonflight::text(**it,"id");
        return {};
    }
};
}
