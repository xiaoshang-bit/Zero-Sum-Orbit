#include "engine_indexed_mesh.hpp"
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <unordered_map>
#include <cstring>
#include <stdexcept>
namespace godot {
namespace {
using EngineVertexKey=std::array<uint32_t,9>;
struct Hash {size_t operator()(const EngineVertexKey& key) const {size_t hash=1469598103934665603ull;for(auto value:key){hash^=value;hash*=1099511628211ull;}return hash;}};
std::array<float,9> payload(const NtrVisualVertex& v){return {float(v.point.x),float(-v.point.y),0.f,float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius),float(v.nozzle_u),float(v.nozzle_weight_mean)};}
}
std::string engine_geometry_cache_key(const moonflight::Json& def,bool detail){
    std::string name;
    if(!moonflight::text(def,"rcsVariant").empty())name="rcs:"+moonflight::text(def,"rcsVariant")+":"+moonflight::Json(moonflight::number(def,"rcsDirectionCount",1)).dump()+":"+moonflight::Json(moonflight::number(def,"rcsSingleWidthM")).dump()+":"+moonflight::Json(moonflight::number(def,"rcsSingleHeightM")).dump();
    else if(!moonflight::text(def,"rtgVariant").empty())name="rtg:"+moonflight::text(def,"rtgVariant");
    else if(!moonflight::text(def,"batteryVariant").empty())name="battery:"+moonflight::text(def,"batteryVariant");
    else if(!moonflight::text(def,"ciwsVariant").empty())name="ciws:"+moonflight::text(def,"ciwsVariant");
    else if(!moonflight::text(def,"radarVariant").empty())name="radar:"+moonflight::text(def,"radarVariant");
    else if(!moonflight::text(def,"laserVariant").empty())name="laser:"+moonflight::text(def,"laserVariant");
    else if(!moonflight::text(def,"fusionVariant").empty())name="fusion:"+moonflight::text(def,"fusionVariant");
    else if(!moonflight::text(def,"sphereVariant").empty())name="sphere:"+moonflight::text(def,"sphereVariant");
    else{const auto variant=moonflight::text(def,"chemicalVariant");name=variant.empty()?"ntr:"+moonflight::text(def,"ntrVariant"):"chemical:"+variant;}
    // Local geometry is independent of zoom, transforms, fuel and temperature.
    return name+":"+moonflight::Json(moonflight::number(def,"width")).dump()+":"+moonflight::Json(moonflight::number(def,"height")).dump()+":"+(detail?"detail":"plain");
}
EngineIndexedMesh index_engine_triangles(const std::vector<NtrVisualTriangle>& triangles){
    EngineIndexedMesh result;const size_t count=triangles.size()*3;
    if(count>1000000)throw std::runtime_error("Procedural engine exceeds bounded triangle input budget");
    std::unordered_map<EngineVertexKey,int32_t,Hash> unique;unique.reserve(count);result.indices.resize(count);size_t cursor=0;
    for(const auto& triangle:triangles)for(const auto& vertex:triangle){auto values=payload(vertex);for(auto value:values)if(!std::isfinite(value))throw std::runtime_error("Non-finite procedural engine attribute");
        EngineVertexKey key;std::memcpy(key.data(),values.data(),sizeof(key));auto found=unique.find(key);int32_t index;
        if(found!=unique.end())index=found->second;
        else{index=int32_t(result.vertices.size());unique.emplace(key,index);result.vertices.push_back({values[0],values[1],values[2]});result.uv.push_back({values[3],values[4]});result.optical.push_back({values[5],values[6]});result.thermal.push_back({values[7],values[8]});}
        result.indices.set(cursor++,index);
    }
    return result;
}
Ref<ArrayMesh> EngineIndexedMesh::finish() const {
    Ref<ArrayMesh> mesh;if(vertices.is_empty()||indices.is_empty())return mesh;
    if(uv.size()!=vertices.size()||optical.size()!=vertices.size()||thermal.size()!=vertices.size()||indices.size()%3)throw std::runtime_error("Invalid indexed procedural engine surface");
    PackedColorArray colors;colors.resize(vertices.size());colors.fill(Color(1,1,1,1));
    PackedFloat32Array data;data.resize(optical.size()*4);auto* target=data.ptrw();for(int64_t i=0;i<optical.size();++i){target[i*4]=optical[i].x;target[i*4+1]=optical[i].y;target[i*4+2]=thermal[i].x;target[i*4+3]=thermal[i].y;}
    Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=vertices;arrays[Mesh::ARRAY_COLOR]=colors;arrays[Mesh::ARRAY_TEX_UV]=uv;arrays[Mesh::ARRAY_CUSTOM0]=data;arrays[Mesh::ARRAY_INDEX]=indices;
    const auto flags=BitField<Mesh::ArrayFormat>(uint64_t(Mesh::ARRAY_FORMAT_CUSTOM0)|(uint64_t(Mesh::ARRAY_CUSTOM_RGBA_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT));
    mesh.instantiate();mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays,Array(),Dictionary(),flags);return mesh;
}
Ref<ArrayMesh> EngineIndexedMesh::finish_emission() const {
    Ref<ArrayMesh> mesh;if(vertices.is_empty()||indices.is_empty())return mesh;
    if(indices.size()%3)throw std::runtime_error("Invalid indexed procedural emission surface");
    PackedColorArray colors;colors.resize(vertices.size());colors.fill(Color(1,1,1,1));
    Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=vertices;arrays[Mesh::ARRAY_COLOR]=colors;arrays[Mesh::ARRAY_INDEX]=indices;
    mesh.instantiate();mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);return mesh;
}
size_t EngineIndexedMesh::reserved_bytes(bool include_emission) const {
    // Body: position3, color4, UV2 and custom4; optional white mask: position3
    // and color4. Propulsion heat lives in the body shader and needs no mask.
    const size_t channels=13+(include_emission?7:0);
    return size_t(vertices.size())*channels*sizeof(float)*2+size_t(indices.size())*sizeof(int32_t)*(include_emission?4:2);
}
moonflight::Json engine_indexed_mesh_self_test(){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(why);};
    moonflight::Json shape={{"chemicalVariant","be4-rp1-custom"},{"width",4.3},{"height",1.94}},other=shape;
    other["fuelKg"]=100;other["temperatureK"]=1100;other["mirrored"]=true;
    check(engine_geometry_cache_key(shape,true)==engine_geometry_cache_key(other,true),"Equivalent physical geometry shares a template independently of resource state and handedness");
    other["height"]=2.;check(engine_geometry_cache_key(shape,true)!=engine_geometry_cache_key(other,true),"Different physical dimensions cannot reuse an engine mesh");
    other=shape;other["chemicalVariant"]="f1";check(engine_geometry_cache_key(shape,true)!=engine_geometry_cache_key(other,true),"Different engine models cannot reuse an engine mesh");
    check(engine_geometry_cache_key(shape,true)!=engine_geometry_cache_key(shape,false),"Distinct manufactured-detail levels retain separate templates");
    moonflight::Json hardware={{"rcsVariant","hydrazine"},{"rcsDirectionCount",1},{"rcsSingleWidthM",.116},{"rcsSingleHeightM",.18},{"width",.116},{"height",.18}},mode=hardware;
    mode["rcsDirectionCount"]=2;check(engine_geometry_cache_key(hardware,true)!=engine_geometry_cache_key(mode,true),"RCS local nozzle modes cannot alias the same indexed template");
    mode=hardware;mode["rcsVariant"]="cold-nitrogen";check(engine_geometry_cache_key(hardware,true)!=engine_geometry_cache_key(mode,true),"Distinct RCS pressure vessels and valve layouts keep their own geometry");
    mode=hardware;mode.erase("rcsVariant");mode["batteryVariant"]="space-5kwh";check(engine_geometry_cache_key(hardware,true)!=engine_geometry_cache_key(mode,true),"A battery never aliases an equal-sized thruster mesh");
    mode=hardware;mode["temperatureK"]=950;mode["fuelKg"]=0;mode["angle"]=1.;mode["mirrored"]=true;check(engine_geometry_cache_key(hardware,true)==engine_geometry_cache_key(mode,true),"RCS template sharing survives zoom-independent pose and resource state");
    moonflight::Json cannon={{"ciwsVariant","1130"},{"width",4.38},{"height",3.50}},aimed=cannon;aimed["gunAimAngle"]=1.;aimed["ammo"]=17;aimed["capacityRounds"]=3600;aimed["mirrored"]=true;check(engine_geometry_cache_key(cannon,true)==engine_geometry_cache_key(aimed,true),"CIWS pose, resource and magazine design scale share neutral layer templates");aimed=cannon;aimed["ciwsVariant"]="kashtan";check(engine_geometry_cache_key(cannon,true)!=engine_geometry_cache_key(aimed,true),"Distinct CIWS layer sets never alias equal physical dimensions");
    moonflight::Json laser={{"laserVariant","sphere-small"},{"width",.9},{"height",1.1}},slewed=laser;slewed["laserAimAngle"]=1.4;slewed["lastLaserOpticalW"]=12000;slewed["angle"]=2.;slewed["mirrored"]=true;check(engine_geometry_cache_key(laser,true)==engine_geometry_cache_key(slewed,true),"Laser neutral layers share templates across aim, firing, rotation and mirroring");slewed=laser;slewed["laserVariant"]="side-small";check(engine_geometry_cache_key(laser,true)!=engine_geometry_cache_key(slewed,true),"Laser variants never alias even when their physical envelope matches");
    moonflight::Json rtg={{"rtgVariant","050"},{"width",.5},{"height",.65}},rtg_other=rtg;rtg_other["rtgVariant"]="150";check(engine_geometry_cache_key(rtg,true)!=engine_geometry_cache_key(rtg_other,true),"RTG reference variants cannot alias even at equal envelope sizes");rtg_other=rtg;rtg_other["temperatureK"]=1200;rtg_other["mirrored"]=true;check(engine_geometry_cache_key(rtg,true)==engine_geometry_cache_key(rtg_other,true),"RTG heat and handedness share immutable metre-space geometry");
    NtrVisualVertex a{{0,0},0,0,1,0,0},b{{1,0},1,0,1,0,0},c{{1,1},1,1,1,0,0},d{{0,1},0,1,1,0,0};
    auto red=a;red.material=10;auto normal=a;normal.slope=.2;auto radius=a;radius.radius=2;
    std::vector<NtrVisualTriangle> triangles{{a,b,c},{a,c,d},{red,b,c},{normal,b,c},{radius,b,c}};
    auto indexed=index_engine_triangles(triangles);check(indexed.vertices.size()==7,"Indexed engine preserves material, normal and radius discontinuities at coincident positions");check(indexed.indices.size()==15,"Indexed engine retains every triangle in original draw order");
    size_t cursor=0;for(const auto& triangle:triangles)for(const auto& source:triangle){const int index=indexed.indices[cursor++];const auto v=indexed.vertices[index];const auto uv=indexed.uv[index],optical=indexed.optical[index],thermal=indexed.thermal[index];const std::array<float,9> actual{v.x,v.y,v.z,uv.x,uv.y,optical.x,optical.y,thermal.x,thermal.y};const auto expected=payload(source);check(std::memcmp(actual.data(),expected.data(),sizeof(actual))==0,"Expanding engine indices reconstructs exact original float32 positions and shader attributes");}
    return {{"passed",true},{"assertions",assertions},{"scope","Lossless vertex reuse, preserved draw order, and separate UV/material/normal/radius seams"}};
}
}
