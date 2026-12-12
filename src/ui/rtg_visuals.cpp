#include "rtg_visuals.hpp"
#include "engine_indexed_mesh.hpp"
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <set>
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
// Brushed aluminium, polished collar, black stippled fin, machined rail,
// recessed socket, fastener and dark insulator: these reuse physical finishes
// already filtered in metre coordinates by mf_battery_finish.
constexpr int finish[]={14,15,16,20,19,20,22};
}
std::vector<NtrVisualTriangle> rtg_visual_triangles(const Json& definition,bool detail){
    const auto shape=rtg_visual_geometry(definition,detail);std::vector<NtrVisualTriangle> out;out.reserve(shape.triangles.size());
    for(const auto& triangle:shape.triangles){NtrVisualTriangle t;for(size_t i=0;i<3;++i){const auto& v=triangle[i];const int material=int(v.material);if(material<0||material>=int(std::size(finish)))throw std::runtime_error("Invalid RTG surface finish");t[i]={v.point,v.uv.x,v.uv.y,-4.+v.ny,finish[material],v.nx/std::max(.02,v.nz)};}out.push_back(t);}return out;
}
Json rtg_visual_self_test(){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("RTG visual: ")+why);};Json models=Json::array();size_t reserved=0,templates=0;
    for(const char* variant:{"050","150","500"}){
        Json d={{"rtgVariant",variant}};const auto full=rtg_visual_triangles(d,true),plain=rtg_visual_triangles(d,false);const auto source=rtg_visual_geometry(d,true);
        check(!plain.empty()&&full.size()>plain.size(),"both physical LODs keep the complete reference silhouette and detailed mode adds small hardware");check(full.size()<15000,"RTG triangles stay within the bounded hardware budget");check(source.fasteners>=12&&source.clamp_brackets>=6&&source.fin_panels>=4,"reference fasteners, clamp pairs and fin panels remain explicit geometry");
        std::set<int> materials;
        for(size_t k=0;k<full.size();++k){const auto& t=full[k];const auto a=t[1].point-t[0].point,b=t[2].point-t[0].point;check(std::abs(a.x*b.y-a.y*b.x)>1e-16,"all visible RTG triangles have physical area");for(size_t i=0;i<3;++i){const auto& v=t[i];const auto& original=source.triangles[k][i];check(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.axial)&&std::isfinite(v.across)&&std::isfinite(v.radius)&&std::isfinite(v.slope),"positions, local metres and analytic normals are finite");check(v.point.x==original.point.x&&v.point.y==original.point.y&&v.axial==original.uv.x&&v.across==original.uv.y,"reference positions and continuous physical-coordinate grain survive conversion");check(v.material>=14&&v.material<=22,"RTG uses established physical hardware finishes");check(std::abs(v.radius+4.-original.ny)<1e-12,"cylinder transverse normals remain continuous without tagged UV derivatives");materials.insert(v.material);}}
        check(materials.count(14)&&materials.count(15)&&materials.count(16)&&materials.count(19)&&materials.count(20),"silver body, polished collars, black fins, rails and real sockets remain distinct");
        for(const auto* triangles:{&full,&plain}){auto indexed=index_engine_triangles(*triangles);auto mesh=indexed.finish();check(mesh.is_valid()&&mesh->get_surface_count()==1,"each RTG LOD is one losslessly indexed immutable surface");const auto arrays=mesh->surface_get_arrays(0);const PackedFloat32Array optical=arrays[Mesh::ARRAY_CUSTOM0];check(optical.size()==indexed.vertices.size()*4,"actual indexed roundtrip retains optical coordinates and the added independent thermal channels");for(int64_t i=0;i<indexed.optical.size();++i)check(optical[i*4]==indexed.optical[i].x&&optical[i*4+1]==indexed.optical[i].y&&optical[i*4+2]==indexed.thermal[i].x&&optical[i*4+3]==indexed.thermal[i].y,"GPU input stores physical coordinates, normals and inactive RTG thermal channels exactly");reserved+=indexed.reserved_bytes();++templates;}
        const auto key=engine_geometry_cache_key(d,true);auto live=d;live["temperatureK"]=1500.;live["mirrored"]=true;live["health"]=.2;check(key==engine_geometry_cache_key(live,true),"temperature, damage fraction and mirrored placement do not duplicate immutable RTG geometry");check(key!=engine_geometry_cache_key(d,false),"RTG manufacturing detail has a distinct bounded cache entry");
        models.push_back({{"variant",variant},{"detailedTriangles",full.size()},{"plainTriangles",plain.size()},{"fasteners",source.fasteners},{"finPanels",source.fin_panels},{"edgeRails",source.edge_rails},{"clampBrackets",source.clamp_brackets},{"baseBraces",source.base_braces}});
    }
    check(templates==6&&reserved<6*1024*1024,"three RTGs and both LODs fit a conservative six-MiB shared CPU/GPU budget");
    return {{"passed",true},{"assertions",assertions},{"models",models},{"indexedTemplates",templates},{"conservativeIndexedReservedBytes",reserved},{"scope","three reference RTG physical meshes; real bolt/clamp/fin geometry, analytic metal normals, shared metre-space finishes, actual indexed optical/thermal GPU payload, bounded LOD and shared cache; no bitmap sampling"}};
}
}
