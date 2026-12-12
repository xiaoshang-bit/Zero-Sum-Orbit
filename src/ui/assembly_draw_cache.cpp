#include "assembly_draw_cache.hpp"
#include "assembly_draw_order.hpp"
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <cfloat>
#include "core/catalog.hpp"
#include "core/editing.hpp"
#include "tank_surface_shader.hpp"
#include "readonly_visual_definitions.hpp"
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <unordered_map>

using namespace moonflight;
namespace godot {
namespace {
struct Command {Ref<ArrayMesh> mesh;Transform2D transform;Color color;};
struct Run {std::vector<size_t> commands;RID multimesh;};
struct Key {
    const Catalog* catalog=nullptr;uint64_t epoch=0;Json parts,preferences,selection;Vec2d center;Vector2 viewport;double scale=0,angle=0,time=0;bool selected=false,external=false;uint64_t definition_proof=0;
    bool same_parts(const Catalog& c,const Json& p)const{const auto proof=readonly_visual_definitions().prepared_revision(c,p);return proof&&definition_proof?proof==definition_proof:parts==p;}
    bool matches(MoonFlightApp& app,MoonFlightCanvas* view,const Json& p,Vec2d c,double s,double a,bool selection_enabled)const{
        return catalog==app.catalog.get()&&epoch==app.catalog->definition_epoch()&&center.x==c.x&&center.y==c.y&&scale==s&&angle==a&&viewport==view->get_size()&&selected==selection_enabled&&external==bool(app.get_meta("assembly_external_view",false))&&time==(app.sim?app.sim->time:0.)&&preferences==app.preferences&&selection==app.editor->selection&&same_parts(*app.catalog,p);
    }
};
struct Cache {Key key;std::vector<Command> commands;std::vector<Run> runs;Ref<Material> material;Json counters=Json::object();bool valid=false;};
std::unordered_map<MoonFlightCanvas*,Cache> caches;
MoonFlightCanvas* recording_view=nullptr;Cache* recording=nullptr;Json initial_counters;bool recording_safe=false;
void release_runs(Cache& cache){if(auto* server=RenderingServer::get_singleton())for(const auto& run:cache.runs)if(run.multimesh.is_valid())server->free_rid(run.multimesh);cache.runs.clear();}
bool eligible(MoonFlightApp& app,MoonFlightCanvas* view,const Json& parts){return view&&view->context=="assembly"&&parts.size()>=256&&app.catalog&&app.editor&&app.editor->selection.empty()&&!flag(app.preferences,"showPartBoxes")&&!flag(app.preferences,"disableAssemblyCommandCache");}
void build_runs(Cache& cache){
    auto* server=RenderingServer::get_singleton();
    std::vector<std::vector<size_t>> groups;
    bool orderable=cache.material.is_null()||cache.material==tank_surface_canvas_shader();
    std::unordered_map<uint64_t,AABB> local_bounds;std::vector<AssemblyDrawBox> bounds;bounds.reserve(cache.commands.size());
    for(const auto& command:cache.commands){if(!orderable)break;const auto id=command.mesh->get_rid().get_id();auto found=local_bounds.find(id);
        if(found==local_bounds.end()){
            // The common shader displaces only authored plumes. Unknown shader
            // materials and those actual UV tags must keep their original order.
            for(int surface=0;surface<command.mesh->get_surface_count()&&orderable;++surface){if(command.mesh->surface_get_material(surface).is_valid()){orderable=false;break;}Array arrays=command.mesh->surface_get_arrays(surface);const Variant value=arrays[Mesh::ARRAY_TEX_UV];if(value.get_type()==Variant::NIL)continue;if(value.get_type()!=Variant::PACKED_VECTOR2_ARRAY){orderable=false;break;}PackedVector2Array uv=value;for(int64_t i=0;i<uv.size();++i)if(!std::isfinite(uv[i].x)||uv[i].x<=-9000.5f){orderable=false;break;}}
            found=local_bounds.emplace(id,command.mesh->get_aabb()).first;
        }
        const auto& box=found->second;const auto& t=command.transform;AssemblyDrawBox projected{INFINITY,INFINITY,-INFINITY,-INFINITY,id};
        float magnitude=std::abs(t[2].x)+std::abs(t[2].y);
        for(float x:{box.position.x,box.position.x+box.size.x})for(float y:{box.position.y,box.position.y+box.size.y}){const auto point=t.xform(Vector2(x,y));projected.x0=std::min(projected.x0,point.x);projected.x1=std::max(projected.x1,point.x);projected.y0=std::min(projected.y0,point.y);projected.y1=std::max(projected.y1,point.y);magnitude=std::max(magnitude,std::abs(x)*(std::abs(t[0].x)+std::abs(t[0].y))+std::abs(y)*(std::abs(t[1].x)+std::abs(t[1].y)));}
        const float pad=1.f+32*FLT_EPSILON*magnitude;projected.x0-=pad;projected.y0-=pad;projected.x1+=pad;projected.y1+=pad;
        if(!std::isfinite(projected.x0+projected.x1+projected.y0+projected.y1)||std::max({std::abs(projected.x0),std::abs(projected.x1),std::abs(projected.y0),std::abs(projected.y1)})>1.e7f)orderable=false;bounds.push_back(projected);
    }
    if(orderable)groups=group_assembly_draws(bounds);
    else for(size_t i=0;i<cache.commands.size();++i){if(i&&cache.commands[i].mesh==cache.commands[i-1].mesh)groups.back().push_back(i);else groups.push_back({i});}
    for(auto& indices:groups){Run run;run.commands=std::move(indices);const auto count=run.commands.size(),first=run.commands.front();
        if(count>=4){run.multimesh=server->multimesh_create();server->multimesh_allocate_data(run.multimesh,int(count),RenderingServer::MULTIMESH_TRANSFORM_2D,true);server->multimesh_set_mesh(run.multimesh,cache.commands[first].mesh->get_rid());PackedFloat32Array buffer;buffer.resize(int64_t(count)*12);auto* values=buffer.ptrw();
            for(size_t j=0;j<count;++j){const auto& command=cache.commands[run.commands[j]];const auto& t=command.transform;auto* p=values+j*12;p[0]=t[0].x;p[1]=t[1].x;p[2]=0;p[3]=t[2].x;p[4]=t[0].y;p[5]=t[1].y;p[6]=0;p[7]=t[2].y;p[8]=command.color.r;p[9]=command.color.g;p[10]=command.color.b;p[11]=command.color.a;}
            server->multimesh_set_buffer(run.multimesh,buffer);server->multimesh_set_visible_instances(run.multimesh,int(count));}
        cache.runs.push_back(std::move(run));
    }
}
}
bool replay_assembly_meshes(MoonFlightApp& app,MoonFlightCanvas* view,const Json& parts,Vec2d center,double scale,double angle,bool selected){
    if(!eligible(app,view,parts))return false;auto found=caches.find(view);if(found==caches.end()||!found->second.valid||!found->second.key.matches(app,view,parts,center,scale,angle,selected))return false;auto& cache=found->second;
    view->lighting_parts=nullptr;
    if(view->get_material()!=cache.material)view->set_material(cache.material);
    if(cache.material.is_valid()){
        // A sidebar preview shares this shader. Restore its immutable-view
        // uniforms even if that other canvas refreshed them between redraws.
        configure_armor_surface_shader(*app.catalog);Ref<ShaderMaterial> shader=cache.material;
        if(shader.is_valid()){shader->set_shader_parameter("mf_pattern_density",std::clamp(number(app.preferences,"patternScale",.5),.125,2.));shader->set_shader_parameter("mf_roughness_scale",std::clamp(number(app.preferences,"materialRoughnessScale",1.),.55,1.4));}
    }
    auto* server=RenderingServer::get_singleton();size_t batches=0,direct=0;
    for(const auto& run:cache.runs){if(run.multimesh.is_valid()){view->part_visual_meshes.push_back(cache.commands[run.commands.front()].mesh);server->canvas_item_add_multimesh(view->get_canvas_item(),run.multimesh);++batches;}else for(size_t i:run.commands){const auto& command=cache.commands[i];view->part_visual_meshes.push_back(command.mesh);view->draw_mesh(command.mesh,Ref<Texture2D>(),command.transform,command.color);++direct;}}
    for(const auto& item:cache.counters.items())view->effect_counts[item.key()]=number(view->effect_counts,item.key())+item.value().get<double>();
    view->effect_counts["assemblyCommandCacheHits"]=number(view->effect_counts,"assemblyCommandCacheHits")+1;view->effect_counts["assemblyCommandMeshes"]=cache.commands.size();view->effect_counts["assemblyInstanceBatches"]=batches;view->effect_counts["assemblyDirectMeshCalls"]=direct;return true;
}
void begin_assembly_mesh_capture(MoonFlightApp& app,MoonFlightCanvas* view,const Json& parts,Vec2d center,double scale,double angle,bool selected){
    if(recording||!eligible(app,view,parts))return;auto& cache=caches[view];release_runs(cache);cache.valid=false;cache.commands.clear();cache.counters=Json::object();
    cache.key={app.catalog.get(),app.catalog->definition_epoch(),parts,app.preferences,app.editor->selection,center,view->get_size(),scale,angle,app.sim?app.sim->time:0.,selected,bool(app.get_meta("assembly_external_view",false))};cache.key.definition_proof=readonly_visual_definitions().prepared_revision(*app.catalog,parts);recording_view=view;recording=&cache;initial_counters=view->effect_counts;recording_safe=true;
}
void finish_assembly_mesh_capture(MoonFlightCanvas* view){
    if(recording_view!=view||!recording)return;auto& cache=*recording;
    if(recording_safe){cache.material=view->get_material();for(const auto& item:view->effect_counts.items())if(item.value().is_number()&&item.key().find("Ms")==std::string::npos&&item.key().find("Cache")==std::string::npos){double delta=item.value().get<double>()-number(initial_counters,item.key());cache.counters[item.key()]=delta;}build_runs(cache);cache.valid=true;}else cache.commands.clear();recording=nullptr;recording_view=nullptr;
}
void assembly_mesh_capture_nonmesh(MoonFlightCanvas* view){if(recording_view==view)recording_safe=false;}
void abort_assembly_mesh_capture(MoonFlightCanvas* view){if(recording_view==view&&recording){recording->valid=false;recording->commands.clear();recording=nullptr;recording_view=nullptr;}}
void draw_recordable_mesh(MoonFlightCanvas* view,const Ref<ArrayMesh>& mesh,const Transform2D& transform,Color color){
    if(mesh.is_null())return;if(recording_view==view&&recording_safe){if(recording->commands.size()>=50000)recording_safe=false;else recording->commands.push_back({mesh,transform,color});}view->part_visual_meshes.push_back(mesh);view->draw_mesh(mesh,Ref<Texture2D>(),transform,color);
}
void clear_assembly_mesh_cache(MoonFlightCanvas* view){if(!view){for(auto& item:caches)release_runs(item.second);caches.clear();recording_view=nullptr;recording=nullptr;return;}auto found=caches.find(view);if(found!=caches.end()){release_runs(found->second);caches.erase(found);}if(recording_view==view){recording_view=nullptr;recording=nullptr;}}
}
