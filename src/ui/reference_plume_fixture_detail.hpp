#pragma once
#include "reference_plume_model.hpp"
#include "exhaust_visual_mesh.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/material.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>
#include <tuple>
namespace godot::reference_fixture {
using namespace moonflight;
struct AuthoredFrame {std::vector<ReferencePlumeVertex> vertices;Vec2d minimum{},maximum{};double width=1;Ref<ArrayMesh> mesh;};
// Independent editor-side oracle: evaluate the original program, collect the
// three editor draw passes, and undo only its connection anchor's rigid pose.
// It deliberately does not call reference_plume_frame/position/scale.
inline AuthoredFrame authored_frame(const Json& profile,double time,int samples){
 const auto& plume=profile.at("plume");const auto raw=plume_frame(plume,time,samples);AuthoredFrame out;
 double x=0,y=0,angle=0,emitter_scale=1;if(!plume.at("emitters").empty()){const auto& anchor=plume.at("emitters")[0];x=number(anchor,"x");y=number(anchor,"y");angle=number(anchor,"angle")*PI/180;emitter_scale=number(anchor,"scale");}
 double gas=0,particles=0;for(const auto& layer:plume.at("layers"))if(flag(layer,"enabled")){auto& width=text(layer,"type")=="gas"?gas:particles;width=std::max(width,number(layer,"widthM"));}out.width=(gas>0?gas:particles)*emitter_scale;if(out.width<=0)out.width=1;
 std::vector<ReferencePlumeVertex> glow,gas_vertices,particle_vertices;
 auto put=[&](std::vector<ReferencePlumeVertex>& target,Vec2d point,std::array<float,4> color){const double dx=point.x-x,dy=point.y-y,c=std::cos(angle),s=std::sin(angle);point={dx*c+dy*s,-dx*s+dy*c};target.push_back({point,color});out.minimum.x=std::min(out.minimum.x,point.x);out.minimum.y=std::min(out.minimum.y,point.y);out.maximum.x=std::max(out.maximum.x,point.x);out.maximum.y=std::max(out.maximum.y,point.y);};
 auto disk=[&](std::vector<ReferencePlumeVertex>& target,Vec2d at,double radius,std::array<float,4> color){auto edge=color;edge[3]=0;for(int i=0;i<8;++i){put(target,at,color);for(int corner=0;corner<2;++corner){const double angle=(i+corner)*PI/4;put(target,{at.x+std::cos(angle)*radius,at.y+std::sin(angle)*radius},edge);}}};
 for(const auto& emitter:raw.at("emitters"))for(const auto& layer:emitter.at("layers")){
  for(const auto& strip:layer.at("strips"))for(int index:{0,1,2,0,2,3}){const auto& point=strip.at("points")[index];const auto& color=strip.at("colors")[index];put(gas_vertices,{number(point,"x"),number(point,"y")},{float(color[0].get<double>()),float(color[1].get<double>()),float(color[2].get<double>()),float(color[3].get<double>())});}
  for(const auto& particle:layer.at("particles")){const auto& position=particle.at("position");const auto& rgb=particle.at("color");const Vec2d at{number(position,"x"),number(position,"y")};std::array<float,4> color={float(rgb[0].get<double>()),float(rgb[1].get<double>()),float(rgb[2].get<double>()),float(number(particle,"alpha"))};disk(particle_vertices,at,number(particle,"radius"),color);if(number(particle,"glowAlpha")>0){color[3]=float(number(particle,"glowAlpha"));disk(glow,at,number(particle,"glowRadius"),color);}}
 }
 out.vertices.reserve(glow.size()+gas_vertices.size()+particle_vertices.size());for(const auto* pass:{&glow,&gas_vertices,&particle_vertices})out.vertices.insert(out.vertices.end(),pass->begin(),pass->end());return out;
}
inline Ref<ArrayMesh> upload(AuthoredFrame& authored){
 if(authored.mesh.is_valid()||authored.vertices.empty())return authored.mesh;PackedVector3Array positions;PackedColorArray colors;positions.resize(authored.vertices.size());colors.resize(authored.vertices.size());
 for(size_t i=0;i<authored.vertices.size();++i){const auto& v=authored.vertices[i];positions.set(i,{float(v.point.x),float(v.point.y),0});colors.set(i,{v.color[0],v.color[1],v.color[2],v.color[3]});}
 authored.mesh.instantiate();Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=positions;arrays[Mesh::ARRAY_COLOR]=colors;authored.mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays);return authored.mesh;
}
inline std::map<std::pair<std::string,int64_t>,AuthoredFrame>& authored_cache(){static std::map<std::pair<std::string,int64_t>,AuthoredFrame> cache;return cache;}
inline void clear_authored_cache(){authored_cache().clear();}
inline AuthoredFrame& cached_authored(const Json& profile,double time){
 auto& cache=authored_cache();const int64_t stamp=int64_t(std::floor(time*30));const auto key=std::make_pair(text(profile,"sourceSHA256"),stamp);auto found=cache.find(key);if(found==cache.end()){auto value=authored_frame(profile,double(stamp)/30,32);upload(value);found=cache.emplace(key,std::move(value)).first;}return found->second;
}
inline Vec2d placed_point(Vec2d local,double width,const Json& outlet){const double factor=2*number(outlet,"radius")/width,c=std::cos(number(outlet,"angle")),s=std::sin(number(outlet,"angle"));return {number(outlet,"x")+factor*(local.x*c+local.y*s),number(outlet,"y")+factor*(local.x*s-local.y*c)};}
inline void include(Vec2d point,Vec2d& minimum,Vec2d& maximum){minimum.x=std::min(minimum.x,point.x);minimum.y=std::min(minimum.y,point.y);maximum.x=std::max(maximum.x,point.x);maximum.y=std::max(maximum.y,point.y);}
inline Json rectangle(int x,int y,int width,int height){return {{"x",x},{"y",y},{"width",width},{"height",height}};}
inline String label(const std::string& text){return String::utf8(text.c_str());}
inline Json draw_comparison(MoonFlightApp& app,MoonFlightCanvas* view,const std::string& kind,const std::vector<std::string>& types,double time){
 const bool second=kind.find("main2-")!=std::string::npos||kind.find("rcs2-")!=std::string::npos;const int start=second?4:0,column_width=int(view->get_size().x)/2,row_height=(int(view->get_size().y)-50)/4;const double sampled=std::floor(time*30)/30;Json rows=Json::array();
 view->set_material(Ref<Material>());view->draw_string(app.ui_font,{18,26},label("作者原始程序 · 完整尾焰"),HORIZONTAL_ALIGNMENT_LEFT,-1,18,Color(.9,.94,.98));view->draw_string(app.ui_font,{float(column_width+18),26},label("游戏生产渲染 · 仅根部等比对齐"),HORIZONTAL_ALIGNMENT_LEFT,-1,18,Color(.9,.94,.98));
 for(int index=start;index<std::min(start+4,int(types.size()));++index){
  const int row=index-start,top=50+row*row_height,rect_x=16,rect_y=top+36,rect_w=column_width-32,rect_h=row_height-46;auto part=app.catalog->default_part(types[index],"p-reference-"+std::to_string(index));const auto& definition=app.catalog->definition(part);const bool main=text(definition,"category")=="engine";
  if(!main){const auto outlet=exhaust_outlet(*app.catalog,part,0);part["angle"]=wrap_angle(PI-number(outlet,"angle"));}
  const auto outlets=main?main_engine_exhaust_outlets(*app.catalog,part):Json::array({exhaust_outlet(*app.catalog,part,0)});const auto fuel=main?text(part,"fuelId",text(definition,"fuelId")):text(definition,"resourceId"),id=reference_plume_route(reference_exhaust_document(),fuel,main);const auto& profile=reference_exhaust_document().at("profiles").at(id);auto& authored=cached_authored(profile,time);
  Vec2d minimum{INFINITY,INFINITY},maximum{-INFINITY,-INFINITY};for(double phase_time:{1./30,5./30}){const auto& phase=cached_authored(profile,phase_time);for(const auto& outlet:outlets){include({number(outlet,"x"),number(outlet,"y")},minimum,maximum);for(const auto& vertex:phase.vertices)include(placed_point(vertex.point,phase.width,outlet),minimum,maximum);}}
  const double span_x=std::max(.000001,maximum.x-minimum.x),span_y=std::max(.000001,maximum.y-minimum.y),scale=.96*std::min(rect_w/span_x,rect_h/span_y);const Vec2d midpoint=(minimum+maximum)*.5;
  const Vector2 origin(float(rect_x+rect_w*.5-midpoint.x*scale),float(rect_y+rect_h*.5+midpoint.y*scale)),runtime_origin=origin+Vector2(float(column_width),0);const Transform2D left_parent(0,origin),right_parent(0,runtime_origin);
  const auto mesh=upload(authored);view->effect_meshes.push_back(mesh);Json source_roots=Json::array(),runtime_roots=Json::array();std::vector<ExhaustVisualJet> jets;
  for(const auto& outlet:outlets){Transform2D local(float(-number(outlet,"angle")),Vector2(float(number(outlet,"x")*scale),float(-number(outlet,"y")*scale)));const float factor=float(2*number(outlet,"radius")/authored.width*scale);local[0]*=factor;local[1]*=factor;view->draw_mesh(mesh,Ref<Texture2D>(),left_parent*local);jets.push_back({outlet,{{"referenceProfileId",id}},1.});
   const Vector2 root=origin+Vector2(float(number(outlet,"x")*scale),float(-number(outlet,"y")*scale));source_roots.push_back({{"x",root.x},{"y",root.y}});runtime_roots.push_back({{"x",root.x+column_width},{"y",root.y}});
  }
  const auto stats=draw_reference_exhaust_jets(view,jets,time,scale,right_parent,false,&view->effect_meshes);const auto title=text(definition,"name")+" · "+id;for(int col=0;col<2;++col)view->draw_string(app.ui_font,{float(col*column_width+18),float(top+23)},label(title),HORIZONTAL_ALIGNMENT_LEFT,column_width-36,12,Color(.7,.8,.87));
  rows.push_back({{"typeId",types[index]},{"fuelId",fuel},{"runtimeProfileId",id},{"sourceSHA256",profile.at("sourceSHA256")},{"sourceSampleTimeS",sampled},{"sourceVertexCount",authored.vertices.size()},{"onlyUniformRootFit",true},{"sourceRoot",source_roots},{"runtimeRoot",runtime_roots},{"sourceContentRect",rectangle(rect_x,rect_y,rect_w,rect_h)},{"runtimeContentRect",rectangle(rect_x+column_width,rect_y,rect_w,rect_h)},{"integerColumnOffsetPixels",column_width},{"scalePixelsPerM",scale},{"fitBounds",{{"minimum",{{"x",minimum.x},{"y",minimum.y}}},{"maximum",{{"x",maximum.x},{"y",maximum.y}}}}},{"fitUsesBothAnimationSamples",true},{"drawCounts",stats}});
 }
 return {{"case",kind},{"presentationBench",true},{"nativeRenderer",true},{"rawEditorIndependent",true},{"onlyUniformRootFit",true},{"sourceSampleTimeS",sampled},{"animationTimeS",time},{"samples",32},{"rows",rows},{"inventory",rows},{"cache",reference_exhaust_cache_stats()},{"scope","Left evaluates the complete original editor plume program independently; right uses the production shared GPU instance API. Both use identical full32 samples, raw RGBA, fixed joint-phase bounds, outlet mouths and an integer column translation."}};
}
inline Json draw_many(MoonFlightApp& app,MoonFlightCanvas* view,const std::string& kind,double time){
 const auto id=reference_plume_route(reference_exhaust_document(),"rcs-hydrazine",false);const auto& profile=reference_exhaust_document().at("profiles").at(id);auto& authored=cached_authored(profile,time);const Vec2d extent=authored.maximum-authored.minimum,midpoint=(authored.minimum+authored.maximum)*.5;const double cell_w=int(view->get_size().x)/16.,cell_h=(int(view->get_size().y)-50)/16.,factor=.85*std::min(cell_w/std::max(.000001,extent.x),cell_h/std::max(.000001,extent.y));std::vector<ExhaustVisualJet> jets;
 for(int i=0;i<256;++i){const double root_x=(i%16+.5)*cell_w-midpoint.x*factor,root_y=50+(i/16+.5)*cell_h-midpoint.y*factor;jets.push_back({{{"x",root_x},{"y",-root_y},{"angle",0.},{"radius",authored.width*factor/2}},{{"referenceProfileId",id}},.1+.9*(i%16)/15.});}
 view->set_material(Ref<Material>());const auto stats=draw_reference_exhaust_jets(view,jets,time,1.,Transform2D(),false,&view->effect_meshes);std::set<int64_t> resources;for(const auto& mesh:view->effect_meshes)resources.insert(mesh->get_rid().get_id());bool local_arrays_match=!view->effect_meshes.empty();double gpu_color_quantization_error=0;
 if(local_arrays_match){const auto arrays=view->effect_meshes.front()->surface_get_arrays(0);const PackedVector3Array points=arrays[Mesh::ARRAY_VERTEX];const PackedFloat32Array colors=arrays[Mesh::ARRAY_CUSTOM1];const PackedInt32Array indices=arrays[Mesh::ARRAY_INDEX];local_arrays_match=indices.size()==authored.vertices.size()&&colors.size()==points.size()*4;for(int64_t i=0;local_arrays_match&&i<indices.size();++i){const auto& source=authored.vertices[size_t(i)];const int index=indices[i];local_arrays_match=index>=0&&index<points.size()&&points[index].x==float(source.point.x)&&points[index].y==float(source.point.y);for(int c=0;c<4&&local_arrays_match;++c){const auto expected=uint8_t(std::clamp(source.color[c],0.f,1.f)*255.f);const double error=std::abs(double(colors[index*4+c])-source.color[c]);gpu_color_quantization_error=std::max(gpu_color_quantization_error,error);local_arrays_match=colors[index*4+c]==float(expected)/255.f;}}}
 const bool passed=number(stats,"requestedJets")==256&&number(stats,"drawnJets")==256&&number(stats,"verticesSubmitted")==256*authored.vertices.size()&&number(stats,"worldVerticesBuilt")==0&&number(stats,"subpixel")==0&&number(stats,"gpuUploads")<=1&&resources.size()==1&&local_arrays_match;
 view->draw_string(app.ui_font,{18,28},label("256个完整尾焰 · 共享同一原始GPU程序 · "+std::string(passed?"通过":"失败")),HORIZONTAL_ALIGNMENT_LEFT,-1,18,Color(.9,.94,.98));
 return {{"case",kind},{"passed",passed},{"nativeRenderer",true},{"actualDrawCallback",true},{"rawEditorIndependent",true},{"sourceSampleTimeS",std::floor(time*30)/30},{"runtimeProfileId",id},{"sourceSHA256",profile.at("sourceSHA256")},{"sourceVertexCount",authored.vertices.size()},{"uniqueGpuMeshes",resources.size()},{"gpuLocalArraysMatch",local_arrays_match},{"maxGPUColorQuantizationError",gpu_color_quantization_error},{"gpuColorReadbackTolerance",1./255},{"gpuColorStorage","Godot standard8-bit normalized COLOR channel"},{"drawCounts",stats},{"cache",reference_exhaust_cache_stats()}};
}
}
