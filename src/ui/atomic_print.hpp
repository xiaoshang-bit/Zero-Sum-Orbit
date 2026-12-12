#pragma once
#include "lunar_palette.hpp"
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <algorithm>
#include <cmath>

namespace godot::atomic_print {
using namespace lunar_palette;

// The same three orbits stamp the manual, the launch screen and the workshops.
inline void insignia(Control* c, Vector2 p, float radius, Color line, Color core) {
    for(int orbit=0; orbit<3; ++orbit){
        PackedVector2Array path;
        for(int i=0; i<=64; ++i){
            const float a=i*.09817477f;
            path.push_back(p+Vector2(std::cos(a)*radius,std::sin(a)*radius*.36f).rotated(orbit*1.04719755f-.52f));
        }
        c->draw_polyline(path,line,std::max(1.45f,radius*.095f),true);
    }
    c->draw_circle(p,radius*.19f,core,true,-1,true);
}

inline void stripe(Control* c, Vector2 pos, float w, float h) {
    const float split=std::round(w*.5f), second=std::round(w*.8f);
    c->draw_rect({pos,{split,h}},color(cobalt));
    c->draw_rect({pos+Vector2(split,0),{second-split,h}},color(vermilion));
    c->draw_rect({pos+Vector2(second,0),{w-second,h}},color(orange));
}

inline float paper_width(Vector2 size){
    return std::round(std::clamp(size.x*.368f,size.x*.315f,std::max(size.x*.315f,size.y*.73f)));
}
inline float footer_height(Vector2 size){return std::round(std::clamp(size.y*.042f,28.f,48.f));}

// Painted by the parent control so trim never becomes a hit target or a layout child.
inline void equipment_edge(Control* c, Color accent){
    const float width=c->get_size().x;
    if(width<24)return;
    const float end=std::round(std::min(width*.27f,72.f));
    c->draw_rect({1,0,end,3},accent);
    c->draw_rect({end+3,0,6,3},color(bone));
}
inline void mark(Control* c, Color accent=color(orange)){
    c->connect("draw",callable_mp_static(&equipment_edge).bind(c,accent));
}
}
