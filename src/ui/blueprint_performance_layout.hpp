#pragma once
#include "core/catalog.hpp"
#include "core/collision.hpp"
#include "core/part_limits.hpp"

namespace moonflight {
// Real editable parts, laid out using their authored physical extents. The
// performance scene never substitutes a texture or overlapping hidden copies.
struct BlueprintPerformanceLayout {
    Json blueprint;
    Json family_counts=Json::object();
    double width=0,height=0,cell_width=0,cell_height=0;
    size_t columns=0,rows=0,anchor_index=0;
    Vec2d anchor_local_hit{};
};
inline BlueprintPerformanceLayout blueprint_performance_layout(Catalog& catalog,size_t count,bool same){
    if(!count||count>MAX_BLUEPRINT_PARTS)throw std::invalid_argument("Invalid benchmark part count");
    struct Model {Json part;double cx=0,cy=0,w=0,h=0;Vec2d hit{};};
    std::vector<Model> models;
    for(const auto& item:catalog.parts.items()){
        if(same&&item.key()!="battery-5kwh")continue;
        Model model;model.part=catalog.default_part(item.key(),"p-layout-model");
        double lo_x=INFINITY,hi_x=-INFINITY,lo_y=INFINITY,hi_y=-INFINITY;
        for(const auto& ring:part_extent_hull(catalog,model.part))for(auto p:ring){lo_x=std::min(lo_x,p.x);hi_x=std::max(hi_x,p.x);lo_y=std::min(lo_y,p.y);hi_y=std::max(hi_y,p.y);}
        if(!std::isfinite(lo_x+hi_x+lo_y+hi_y))throw std::runtime_error("Benchmark part has no real hull");
        model.cx=(lo_x+hi_x)*.5;model.cy=(lo_y+hi_y)*.5;model.w=hi_x-lo_x;model.h=hi_y-lo_y;
        double largest=-1;
        for(const auto& ring:part_collision_geometry(catalog,model.part)){double area=0;Vec2d hit{};for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()];area+=a.x*b.y-a.y*b.x;hit=hit+a;}if(std::abs(area)>largest&&!ring.empty()){largest=std::abs(area);model.hit=hit/double(ring.size());}}
        models.push_back(std::move(model));
    }
    if(models.empty())throw std::runtime_error("No real benchmark models");
    BlueprintPerformanceLayout out;
    for(const auto& model:models){out.cell_width=std::max(out.cell_width,model.w+1.);out.cell_height=std::max(out.cell_height,model.h+1.);}
    out.columns=std::max(size_t(1),size_t(std::ceil(std::sqrt(double(count)*1.45*out.cell_height/out.cell_width))));out.rows=(count+out.columns-1)/out.columns;
    out.width=out.columns*out.cell_width;out.height=out.rows*out.cell_height;
    if(std::max(out.width,out.height)>.99*MAX_BLUEPRINT_COORDINATE_M*2)throw std::runtime_error("Benchmark layout exceeds real editor coordinate range");
    out.anchor_index=std::min(count-1,(out.rows/2)*out.columns+out.columns/2);
    Json parts=Json::array();parts.get_ref<Json::array_t&>().reserve(count);
    for(size_t i=0;i<count;++i){const auto& model=models[i%models.size()];auto p=model.part;p["id"]="p-blueprint-perf-"+std::to_string(i);p["x"]=(double(i%out.columns)+.5)*out.cell_width-out.width*.5-model.cx;p["y"]=(double(i/out.columns)+.5)*out.cell_height-out.height*.5-model.cy;const auto type=text(p,"typeId");out.family_counts[type]=number(out.family_counts,type)+1;if(i==out.anchor_index)out.anchor_local_hit=model.hit;parts.push_back(std::move(p));}
    out.blueprint={{"name",same?"10000零件 · 同种卫星电池组件":"10000零件 · 全目录混排"},{"rootId","p-blueprint-perf-0"},{"parts",std::move(parts)}};
    return out;
}
}
