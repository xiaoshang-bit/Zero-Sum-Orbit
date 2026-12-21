#include "exhaust_visual_mesh.hpp"
#include "fusion_plume.hpp"
#include "core/fusion_geometry.hpp"
#include "tank_surface_shader.hpp"
#include "core/presentation.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <map>
#include <tuple>
#include <unordered_map>
#include <cstring>
namespace godot {using namespace moonflight;
namespace {
constexpr size_t cache_budget=32*1024*1024,entry_limit=1024;
struct CacheEntry {AuthoredPlumeModel model;Ref<ArrayMesh> mesh;size_t source_vertices=0,unique_vertices=0,bytes=0,cpu_bytes=0,gpu_bytes=0;uint64_t used=0;};
std::map<std::tuple<std::string,int64_t>,CacheEntry> frames;
std::vector<std::pair<std::string,double>> warm_jobs;size_t warm_cursor=0,cache_bytes=0;uint64_t serial=0,builds=0,hits=0,uploads=0,mesh_hits=0,evictions=0;
void reserve_bytes(size_t wanted,const CacheEntry* keep=nullptr){
 while(!frames.empty()&&(wanted>cache_budget-cache_bytes||frames.size()>=entry_limit)){
  auto oldest=frames.end();for(auto it=frames.begin();it!=frames.end();++it)if(&it->second!=keep&&(oldest==frames.end()||it->second.used<oldest->second.used))oldest=it;
  if(oldest==frames.end())break;cache_bytes-=oldest->second.bytes;frames.erase(oldest);++evictions;
 }
 if(wanted>cache_budget-cache_bytes)throw std::runtime_error("Authored editor plume frame exceeds CPU/GPU cache budget");
}
// Static normalized meshes are shared between all examples of the same
// nozzle, independent of camera, time, throttle and physical mounting.
CacheEntry& fusion_sample(const Json& look,bool simple){
 const auto key=std::make_tuple(text(look,"referenceProfileId"),int64_t(-1-int(simple)-2*int(flag(look,"enhanced"))));
 auto found=frames.find(key);
 if(found!=frames.end()){found->second.used=++serial;++hits;return found->second;}
 CacheEntry value;value.model=fusion_plume_model(look,simple);
 value.source_vertices=value.model.vertices.size();
 value.bytes=value.cpu_bytes=value.model.vertices.capacity()*sizeof(AuthoredPlumeVertex)+1024;
 value.used=++serial;reserve_bytes(value.bytes);cache_bytes+=value.bytes;++builds;
 return frames.emplace(key,std::move(value)).first->second;
}
CacheEntry& sample(const std::string& id,double time){
 const auto& profile=reference_exhaust_document().at("profiles").at(id);const auto key=std::make_tuple(id,reference_plume_phase(profile,time));auto found=frames.find(key);
 if(found!=frames.end()){found->second.used=++serial;++hits;return found->second;}
 CacheEntry value;value.model=authored_plume_model(profile,reference_plume_sample_time(time),32);value.source_vertices=value.model.vertices.size();value.cpu_bytes=value.model.vertices.capacity()*sizeof(AuthoredPlumeVertex)+id.size()+1024;value.bytes=value.cpu_bytes;value.used=++serial;reserve_bytes(value.bytes);cache_bytes+=value.bytes;++builds;return frames.emplace(key,std::move(value)).first->second;
}
using VertexKey=std::array<uint32_t,9>;
struct VertexHash {size_t operator()(const VertexKey& k)const{size_t value=1469598103934665603ull;for(auto q:k){value^=q;value*=1099511628211ull;}return value;}};
const Ref<ArrayMesh>& upload(CacheEntry& entry){
 if(entry.mesh.is_valid()){++mesh_hits;return entry.mesh;}if(entry.model.vertices.empty())return entry.mesh;
 PackedVector3Array points;PackedVector2Array uv;PackedColorArray controls;PackedFloat32Array local,rgba;PackedInt32Array indices;indices.resize(entry.model.vertices.size());
 std::unordered_map<VertexKey,int32_t,VertexHash> shared;shared.reserve(entry.model.vertices.size());size_t cursor=0;
 for(const auto& v:entry.model.vertices){
  const std::array<float,8> data={float(v.point.x),float(v.point.y),float(v.emitter_local.x),float(v.emitter_local.y),float(v.layer_length),float(v.emitter_pose[0]),float(v.emitter_pose[1]),-9001.f};
  VertexKey key;std::memcpy(key.data(),data.data(),sizeof(data));uint32_t packed=0;for(int c=0;c<4;++c)packed|=uint32_t(authored_plume_color_byte(v.color[c]))<<(c*8);key[8]=packed;
  auto found=shared.find(key);int32_t index;
  if(found!=shared.end())index=found->second;
  else{index=int32_t(points.size());shared.emplace(key,index);points.push_back({data[0],data[1],0});uv.push_back({-9001,data[6]});controls.push_back(Color(1,1,1,1));for(int c=2;c<6;++c)local.push_back(data[c]);for(int c=0;c<4;++c)rgba.push_back(float((packed>>(c*8))&255)/255.f);}
  indices.set(cursor++,index);
 }
 entry.unique_vertices=size_t(points.size());const size_t gpu=entry.unique_vertices*(3*sizeof(float)+2*sizeof(float)+4+4*sizeof(float)+4*sizeof(float))+size_t(indices.size())*sizeof(int32_t);
 const size_t wanted=gpu*2+1024;if(wanted>entry.bytes)reserve_bytes(wanted-entry.bytes,&entry);
 Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=points;arrays[Mesh::ARRAY_COLOR]=controls;arrays[Mesh::ARRAY_TEX_UV]=uv;arrays[Mesh::ARRAY_CUSTOM0]=local;arrays[Mesh::ARRAY_CUSTOM1]=rgba;arrays[Mesh::ARRAY_INDEX]=indices;
 const auto flags=BitField<Mesh::ArrayFormat>(uint64_t(Mesh::ARRAY_FORMAT_CUSTOM0)|uint64_t(Mesh::ARRAY_FORMAT_CUSTOM1)|(uint64_t(Mesh::ARRAY_CUSTOM_RGBA_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT)|(uint64_t(Mesh::ARRAY_CUSTOM_RGBA_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT));
 entry.mesh.instantiate();entry.mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays,Array(),Dictionary(),flags);
 // Keep the editor's exact UNORM8 color values, but transport four floats:
 // the GLES CanvasItem path does not expose all RGBA8 custom channels.
 cache_bytes=cache_bytes-entry.bytes+wanted;entry.bytes=wanted;entry.cpu_bytes=gpu+1024;entry.gpu_bytes=gpu;std::vector<AuthoredPlumeVertex>().swap(entry.model.vertices);++uploads;return entry.mesh;
}
Ref<ArrayMesh> inspection_mesh(const std::vector<Vector3>& points,const std::vector<Color>& colors){Ref<ArrayMesh> mesh;if(points.empty())return mesh;PackedVector3Array p;PackedColorArray c;p.resize(points.size());c.resize(colors.size());std::copy(points.begin(),points.end(),p.ptrw());std::copy(colors.begin(),colors.end(),c.ptrw());Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=p;arrays[Mesh::ARRAY_COLOR]=c;mesh.instantiate();mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);return mesh;}
}
const Json& reference_exhaust_document(){static const Json document=[](){auto raw=FileAccess::get_file_as_string("res://data/exhaust_plumes.json");if(raw.is_empty())throw std::runtime_error("Authored exhaust resource is missing");auto d=Json::parse(raw.utf8().get_data());validate_reference_plumes(d);return d;}();return document;}
Json reference_exhaust_look(const std::string& fuel,bool main,const Json& def,double exposure_seconds){
 if(main&&fuel=="d-he3"){
    const auto variant=text(def,"fusionVariant");
    const bool pinch=variant=="z-pinch";
    const double radius=fusion_outlet_radius(def);
    const double speed=G0*number(def,"ispSeconds");
    const double density=speed>0.?number(def,"massFlowKgS")/(PI*radius*radius*speed):0.;
    return {{"referenceProfileId","fusion-"+variant},{"exitDensityKgM3",density},{"magnetic",true},
            {"lengthDiameters",number(def,"width")/(2.*radius)},
            {"pulseHz",number(def,"referencePulseHz",pinch?10.:250.)},{"exposureSeconds",exposure_seconds},
            {"halfAngleDeg",pinch?17.:variant=="titan"?10.:8.},
            {"exposure",pinch?.086:variant=="titan"?.061:.044}};
 }
 const auto id=reference_plume_route(reference_exhaust_document(),fuel,main);
 if(id.empty())throw std::runtime_error("No authored exhaust program for "+fuel);
 return {{"referenceProfileId",id}};
}
Json reference_exhaust_cache_stats(){size_t cpu=0,gpu=0,unique=0;for(const auto& item:frames){cpu+=item.second.cpu_bytes;gpu+=item.second.gpu_bytes;unique+=item.second.unique_vertices;}return {{"entries",frames.size()},{"bytes",cache_bytes},{"cpuBytes",cpu},{"gpuBytesEstimated",gpu},{"budgetBytes",cache_budget},{"entryLimit",entry_limit},{"playbackFPS",30},{"fullSamples",32},{"simpleSamples",32},{"forcedPhaseCount",false},{"sampleBuilds",builds},{"cacheHits",hits},{"gpuUploads",uploads},{"gpuMeshHits",mesh_hits},{"evictions",evictions},{"uniqueGpuVertices",unique},{"perThrottleMeshRebuilds",0},{"originalEditorCompositor",true},{"analyticDensityReevaluation",false},{"colorStorage","original editor UNORM8 values via CUSTOM1 float4"},{"placement","shared original editor frame; GPU vertex throttle warp, physical outlet similarity transform"}};}
Json warm_reference_exhaust_step(int maximum_frames){
 if(warm_jobs.empty())for(const auto& item:reference_exhaust_document().at("profiles").items()){const int count=std::clamp(int(std::ceil(number(item.value().at("plume"),"loopSeconds")*30))+1,1,12);for(int i=0;i<count;++i)warm_jobs.emplace_back(item.key(),double(i)/30);}
 for(int i=0;i<std::clamp(maximum_frames,1,4)&&warm_cursor<warm_jobs.size();++i,++warm_cursor){const auto& job=warm_jobs[warm_cursor];upload(sample(job.first,job.second));}
 return {{"completed",warm_cursor},{"total",warm_jobs.size()},{"passed",warm_cursor==warm_jobs.size()},{"cache",reference_exhaust_cache_stats()}};
}
void clear_reference_exhaust_cache(){frames.clear();warm_jobs.clear();cache_bytes=warm_cursor=0;serial=builds=hits=uploads=mesh_hits=evictions=0;}
Json draw_reference_exhaust_jets(CanvasItem* view,const std::vector<ExhaustVisualJet>& jets,double time,double scale,const Transform2D& parent,bool simple,std::vector<Ref<ArrayMesh>>* keepalive){
 if(!view||!std::isfinite(time)||!std::isfinite(scale)||scale<=0)throw std::invalid_argument("Invalid authored exhaust canvas, time or scale");
 const auto before=uploads;Json stats={{"requestedJets",jets.size()},{"drawnJets",0},{"skippedOff",0},{"subpixel",0},{"emptyFrames",0},{"verticesSubmitted",0},{"worldVerticesBuilt",0},{"authoredSubmissions",Json::array()},{"originalEditorCompositor",true}};
 for(const auto& jet:jets){
  const bool magnetic=flag(jet.look,"magnetic");
  const auto response=magnetic?fusion_plume_response(jet.look,jet.level,time):plume_throttle_response(jet.level);if(!response.active){stats["skippedOff"]=number(stats,"skippedOff")+1;continue;}
  const double x=number(jet.outlet,"x"),y=number(jet.outlet,"y"),angle=number(jet.outlet,"angle"),radius=number(jet.outlet,"radius");if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(angle)||!std::isfinite(radius)||radius<=0)throw std::invalid_argument("Invalid physical exhaust outlet");
  const auto id=text(jet.look,"referenceProfileId");auto& entry=magnetic?fusion_sample(jet.look,simple):sample(id,time);const auto& mesh=upload(entry);if(mesh.is_null()){stats["emptyFrames"]=number(stats,"emptyFrames")+1;continue;}
  Transform2D local(float(-angle),Vector2(float(x*scale),float(-y*scale)));const float factor=float(reference_plume_scale(entry.model.root,jet.outlet)*scale);local[0]*=factor;local[1]*=factor;
  const auto material=tank_surface_canvas_shader();if(view->get_material().ptr()!=material.ptr())view->set_material(material);if(keepalive)keepalive->push_back(mesh);view->draw_mesh(mesh,Ref<Texture2D>(),parent*local,Color(float(response.level),1,1,1));
  stats["drawnJets"]=number(stats,"drawnJets")+1;stats["verticesSubmitted"]=number(stats,"verticesSubmitted")+entry.source_vertices;
  if(stats["authoredSubmissions"].size()<32)stats["authoredSubmissions"].push_back({{"profileId",id},{"enhanced",flag(jet.look,"enhanced")},{"pulseHz",number(jet.look,"pulseHz")},{"exitDensityKgM3",number(jet.look,"exitDensityKgM3")},{"level",response.level},{"axialScale",response.axial_scale},{"spreadScale",response.spread_scale},{"opacityScale",response.opacity_scale},{"rootWidthScale",1.},{"sourceSampleTimeS",magnetic?time:reference_plume_sample_time(time)},{"sourceVertices",entry.source_vertices},{"uniqueGpuVertices",entry.unique_vertices},{"meshRID",mesh->get_rid().get_id()}});
 }
 stats["gpuUploads"]=uploads-before;stats["cache"]=reference_exhaust_cache_stats();return stats;
}
Ref<ArrayMesh> build_exhaust_visual_mesh(const std::vector<ExhaustVisualJet>& jets,double time,double scale,bool simple){
 std::vector<Vector3> points;std::vector<Color> colors;
 for(const auto& jet:jets){
  const bool magnetic=flag(jet.look,"magnetic");
  const auto response=magnetic?fusion_plume_response(jet.look,jet.level,time):plume_throttle_response(jet.level);if(!response.active)continue;const auto id=text(jet.look,"referenceProfileId");const auto& entry=magnetic?fusion_sample(jet.look,simple):sample(id,time);AuthoredPlumeModel sampled;const auto* model=&entry.model;
  if(model->vertices.empty()&&entry.source_vertices){sampled=magnetic?fusion_plume_model(jet.look,simple):authored_plume_model(reference_exhaust_document().at("profiles").at(id),reference_plume_sample_time(time),32);model=&sampled;}
  for(const auto& v:model->vertices){const auto at=reference_plume_position(authored_plume_transport(v,response),model->root,jet.outlet);points.push_back({float(at.x*scale),float(-at.y*scale),0});colors.push_back({v.color[0],v.color[1],v.color[2],float(plume_throttle_alpha(v.color[3],response))});}
 }return inspection_mesh(points,colors);
}
}
