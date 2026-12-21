#include "rcs_geometry.hpp"
#include "battery_geometry.hpp"
#include "rtg_geometry.hpp"
#include "kkv_geometry.hpp"
#include "collision.hpp"
#include "ciws_geometry.hpp"
#include "laser_geometry.hpp"
#include "radar_geometry.hpp"
#include "infrared_geometry.hpp"
#include "ntr_geometry.hpp"
#include "fusion_geometry.hpp"
#include "fusion_structure.hpp"
#include "truss_geometry.hpp"
#include "saddle_geometry.hpp"
#include "chemical_engine_collision.hpp"
#include "chemical_engine_geometry.hpp"
#include "armor_frame.hpp"
#include "damage_effects.hpp"
#include "cheats.hpp"
#include "collision_detail.hpp"
#include "json_storage.hpp"
#include "crew_model.hpp"
#include "projectile_broadphase.hpp"
#include "fragment_benchmark.hpp"
#include "debris.hpp"
#include <limits>
#include <unordered_map>
#include <array>
#include <chrono>
#include <cstring>
#include <tuple>
namespace moonflight {
static CollisionGeometry part_geometry(const Catalog&,const Json&,bool,int,const Json* prepared_definition=nullptr);
namespace {
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
Vec2d perpendicular(Vec2d a){return {-a.y,a.x};}
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
CollisionRing box(double x0,double y0,double x1,double y1){return {{x0,y0},{x1,y0},{x1,y1},{x0,y1}};}
CollisionRing ellipse(double x,double y,double rx,double ry,int n=40){CollisionRing p;for(int i=0;i<n;++i){double a=2*PI*i/n;p.push_back({x+rx*std::cos(a),y+ry*std::sin(a)});}return p;}
CollisionRing capsule(double w,double h,bool crew,int segments=24){CollisionRing p;double cap=crew?std::min(w*.22,h*.35):std::min(h*.24,(w-2*std::min(h*.036,w*.045))*.45),length=crew?w:w-2*std::min(h*.036,w*.045);for(int i=0;i<=segments;++i){double a=-PI/2+PI*i/segments;p.push_back({length/2-cap+cap*std::cos(a),h/2*std::sin(a)});}for(int i=0;i<=segments;++i){double a=PI/2+PI*i/segments;p.push_back({-length/2+cap+cap*std::cos(a),h/2*std::sin(a)});}return p;}
CollisionRing medium_ellipse(double x,double y,double rx,double ry,int samples=40){return medium_collision_hull(ellipse(x,y,rx,ry,samples),12);}
struct Bounds{double loX=1e100,loY=1e100,hiX=-1e100,hiY=-1e100;};
Bounds bounds(const CollisionRing& p){Bounds b;for(auto v:p){b.loX=std::min(b.loX,v.x);b.hiX=std::max(b.hiX,v.x);b.loY=std::min(b.loY,v.y);b.hiY=std::max(b.hiY,v.y);}return b;}
bool overlap(const Bounds& a,const Bounds& b,double m){return a.hiX+m>=b.loX&&b.hiX+m>=a.loX&&a.hiY+m>=b.loY&&b.hiY+m>=a.loY;}
thread_local FragmentCollisionStats fragment_stats;
thread_local ContactPassStats rigid_pass_stats,fragment_pass_stats;
struct ContactTimer {
 double* output=nullptr;std::chrono::steady_clock::time_point started;
 explicit ContactTimer(double* result):output(result){if(output)started=std::chrono::steady_clock::now();}
 ~ContactTimer(){if(output)*output+=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();}
};
// Shape inputs cannot change inside a contact pass: responses change the pose,
// velocity, health and impact sites, while authored size/aim/armor stay fixed.
// World bounds may be reused only for bit-identical poses, COM and anchor. An
// impulse or positional correction changes those inputs before the next query.
struct SweptBoundsMemo {
 std::array<double,10> input{};Bounds value;bool valid=false;
};
struct WorldShapesMemo {
 std::array<double,5> input{};CollisionGeometry shapes;bool valid=false;
};
struct CachedContactGeometry {
 CollisionGeometry shapes;Bounds box;Vec2d radius_com;double width=0,height=0,radius=0,sat_tolerance=0;bool radius_valid=false,tolerant_axes=true;
 std::array<WorldShapesMemo,2> world_shapes;unsigned next_world_shapes=0;
 // Two fixed slots retain the swept and endpoint queries without accumulating
 // adaptive CCD samples. Erasing a changed local hull erases its bounds too.
 std::array<SweptBoundsMemo,2> swept_bounds;unsigned next_swept_bounds=0;
};
// Physical shards keep the same explicit local polygon over many integration
// steps. Cache its pure shape and SAT metadata, never a world pose or COM.
// The key uses parsed double bits, preserving signed zeros and vertex order.
struct FragmentGeometryMemo {
 struct Entry {CachedContactGeometry geometry;size_t bytes=0;uint64_t used=0;};
 std::unordered_map<std::string,Entry> entries;size_t bytes=0,peak_entries=0,peak_bytes=0;uint64_t serial=0,hits=0,builds=0,evictions=0;
 static bool key(const Json& part,double width,double height,std::string& result){
  if(!flag(part,"cppFragment")||part.contains("tankShell")||part.contains("tankShellSupport")||!std::isfinite(width)||!std::isfinite(height))return false;
  for(auto field:{"x","y","angle"}){double value=number(part,field);if(value!=0||std::signbit(value))return false;}
  auto polygon=part.find("fragmentPolygon");if(polygon==part.end()||!polygon->is_array()||polygon->size()<3||polygon->size()>128)return false;
  result.reserve(2*sizeof(double)+polygon->size()*2*sizeof(double));auto append=[&](double value){result.append(reinterpret_cast<const char*>(&value),sizeof(value));};append(width);append(height);
  for(const auto& point:*polygon){if(!point.is_object())return false;for(auto field:{"x","y"}){auto value=point.find(field);if(value==point.end()||!value->is_number())return false;double parsed=value->get<double>();if(!std::isfinite(parsed))return false;append(parsed);}}
  return true;
 }
 bool get(const std::string& key,CachedContactGeometry& geometry){auto found=entries.find(key);if(found==entries.end()){++builds;return false;}++hits;found->second.used=++serial;geometry=found->second.geometry;geometry.radius_valid=false;return true;}
 void store(std::string key,const CachedContactGeometry& geometry){
  size_t cost=sizeof(Entry)+key.size()*2;for(const auto& ring:geometry.shapes)cost+=sizeof(CollisionRing)+ring.size()*sizeof(Vec2d)*2;
  constexpr size_t budget=32*1024*1024;if(cost>budget)return;
  while(!entries.empty()&&(entries.size()>=MAX_PHYSICAL_FRAGMENTS||bytes+cost>budget)){auto oldest=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});bytes-=oldest->second.bytes;entries.erase(oldest);++evictions;}
  bytes+=cost;entries.emplace(std::move(key),Entry{geometry,cost,++serial});peak_entries=std::max(peak_entries,entries.size());peak_bytes=std::max(peak_bytes,bytes);
 }
};
thread_local FragmentGeometryMemo fragment_geometry_memo;
// Fixed ordinary hulls share their local shape/SAT metadata across contact
// passes. Turrets, optical heads, launcher doors, frames and saved fragments
// retain their existing paths. That avoids extending the lifetime of the old
// six-decimal aim-key aliases while reusing static tanks/receivers exactly.
struct OrdinaryGeometryMemo {
 using Key=std::tuple<uintptr_t,uint64_t,uintptr_t,std::array<uint64_t,3>,bool,std::string>;
 struct Entry{CachedContactGeometry geometry;size_t bytes=0;uint64_t used=0;};
 std::map<Key,Entry> entries;size_t bytes=0,peak_entries=0,peak_bytes=0;uint64_t serial=0,hits=0,builds=0,evictions=0;
 uintptr_t owner=0;uint64_t epoch=0;
 static bool key(const Catalog& catalog,const Json& part,const Json& definition,Key& output){
  if(flag(part,"cppFragment")||part.contains("cppTrussDamage")||part.contains("cppTrussSpans")||part.contains("cppFusionModules")||part.contains("cppFusionRings")||is_armor_frame(part)||is_vls_definition(definition)||definition.contains("gunId")||definition.contains("infraredId")||is_infrared_optical_definition(definition)||is_laser_definition(definition))return false;
  std::array<uint64_t,3> pose{};size_t index=0;
  for(auto field:{"x","y","angle"}){double value=number(part,field);if(!std::isfinite(value))return false;std::memcpy(&pose[index++],&value,sizeof(value));}
  // Definition identity already covers dimensions, material, armor thickness,
  // panel leaves/deployment and nozzle configuration. These optional authored
  // contours are also read directly by part_geometry, so keep their exact JSON.
  std::string payload;for(auto field:{"fragmentPolygon","tankShell","tankShellSupport"}){auto value=part.find(field);if(value!=part.end()){payload+=field;payload+='=';payload+=value->dump();payload+=';';}}
  output={reinterpret_cast<uintptr_t>(&catalog),catalog.definition_epoch(),reinterpret_cast<uintptr_t>(&definition),pose,flag(part,"mirrored"),std::move(payload)};return true;
 }
 bool get(const Key& key,CachedContactGeometry& geometry){
  // Old generations cannot hit again. Release them together rather than let
  // stale definition identities consume the bounded live-generation budget.
  if(owner!=std::get<0>(key)||epoch!=std::get<1>(key)){entries.clear();bytes=0;owner=std::get<0>(key);epoch=std::get<1>(key);}
  auto found=entries.find(key);if(found==entries.end()){++builds;return false;}++hits;found->second.used=++serial;geometry=found->second.geometry;geometry.radius_valid=false;return true;
 }
 void store(Key key,const CachedContactGeometry& geometry){
  size_t cost=sizeof(Entry)+sizeof(Key)+std::get<5>(key).size()*2;for(const auto& ring:geometry.shapes)cost+=sizeof(CollisionRing)+ring.size()*sizeof(Vec2d)*2;
  constexpr size_t budget=16*1024*1024;if(cost>budget)return;
  while(!entries.empty()&&(entries.size()>=8192||bytes+cost>budget)){auto old=std::min_element(entries.begin(),entries.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});bytes-=old->second.bytes;entries.erase(old);++evictions;}
  bytes+=cost;entries.emplace(std::move(key),Entry{geometry,cost,++serial});peak_entries=std::max(peak_entries,entries.size());peak_bytes=std::max(peak_bytes,bytes);
 }
};
thread_local OrdinaryGeometryMemo ordinary_geometry_memo;
struct ContactGeometryPass {
 bool bounds_enabled=true,profile=false;ContactPassStats stats;uint64_t geometry_revision=0;
 std::unordered_map<const Json*,CachedContactGeometry> shapes;
 CachedContactGeometry& get(const Catalog& catalog,const Json& part){
  auto found=shapes.find(&part);if(found!=shapes.end())return found->second;
  ContactTimer timer(profile?&stats.local_geometry_ms:nullptr);
  CachedContactGeometry entry;const auto& definition=catalog.definition(part);entry.width=number(definition,"width");entry.height=number(definition,"height");std::string fragment_key;
  bool memo=bounds_enabled&&FragmentGeometryMemo::key(part,entry.width,entry.height,fragment_key);
  if(memo&&fragment_geometry_memo.get(fragment_key,entry)){++stats.local_hull_reuses;return shapes.emplace(&part,std::move(entry)).first->second;}
  OrdinaryGeometryMemo::Key ordinary_key;bool ordinary=bounds_enabled&&OrdinaryGeometryMemo::key(catalog,part,definition,ordinary_key);
  if(ordinary&&ordinary_geometry_memo.get(ordinary_key,entry)){++stats.local_hull_reuses;return shapes.emplace(&part,std::move(entry)).first->second;}
  entry.shapes=part_geometry(catalog,part,true,0,&definition);
  for(const auto& ring:entry.shapes){double orientation=0;for(size_t i=0;i<ring.size();++i){auto v=ring[i];entry.box.loX=std::min(entry.box.loX,v.x);entry.box.hiX=std::max(entry.box.hiX,v.x);entry.box.loY=std::min(entry.box.loY,v.y);entry.box.hiY=std::max(entry.box.hiY,v.y);
    auto incoming=v-ring[(i+ring.size()-1)%ring.size()],outgoing=ring[(i+1)%ring.size()]-v;double u=incoming.length(),w=outgoing.length();if(u<1e-12||w<1e-12){entry.tolerant_axes=false;continue;}double turn=cross(incoming,outgoing);if(turn!=0){if(orientation!=0&&std::signbit(turn)!=std::signbit(orientation))entry.tolerant_axes=false;orientation=turn;}double half=(incoming/u+outgoing/w).length()/2-64*std::numeric_limits<double>::epsilon();if(!std::isfinite(half)||half<1e-9){entry.tolerant_axes=false;continue;}entry.sat_tolerance=std::max(entry.sat_tolerance,.00005/half+.000001);
   }if(ring.size()<3||orientation==0)entry.tolerant_axes=false;}
  if(memo)fragment_geometry_memo.store(std::move(fragment_key),entry);
  if(ordinary)ordinary_geometry_memo.store(std::move(ordinary_key),entry);
  ++stats.local_hull_builds;return shapes.emplace(&part,std::move(entry)).first->second;
 }
};
thread_local ContactGeometryPass* geometry_pass=nullptr;
struct ContactPassGuard {
 ContactGeometryPass cache;ContactGeometryPass* previous;ContactPassStats& result;
 ContactPassGuard(bool bounds_enabled,ContactPassStats& out,bool profile=false):previous(geometry_pass),result(out){cache.bounds_enabled=bounds_enabled;cache.profile=profile;geometry_pass=&cache;}
 ~ContactPassGuard(){result=cache.stats;geometry_pass=previous;}
};
// Fixed local hulls are indexed once per contact pass. Queries include the
// complete relative translation and a conservative angular arc, so distant
// parts are rejected without a random collision or frame-time quota.
struct FragmentPartIndex {
 struct Entry {Json* part;Bounds box;int x0=0,x1=0,y0=0,y1=0;bool broad=false;};
 std::vector<Entry> entries;std::vector<size_t> wide;
 std::unordered_map<uint64_t,std::vector<size_t>> cells;
 double cell=2;bool built=false;
 static uint64_t key(int x,int y){return (uint64_t(uint32_t(x))<<32)|uint32_t(y);}
 explicit FragmentPartIndex(const Catalog& catalog,Ship& ship){
  // Capture membership before any contact response, but defer hull construction
  // until a fragment reaches this ship. Responses cannot alter authored shapes.
  for(auto& part:ship.parts)if(live(part))entries.push_back({&part,{}});
 }
 void build(const Catalog& catalog){
  if(built)return;built=true;
  for(auto& entry:entries)entry.box=geometry_pass->get(catalog,*entry.part).box;
  entries.erase(std::remove_if(entries.begin(),entries.end(),[](const auto& entry){return entry.box.loX>entry.box.hiX||entry.box.loY>entry.box.hiY;}),entries.end());
  for(size_t i=0;i<entries.size();++i){auto& entry=entries[i];const auto& b=entry.box;int x0=int(std::floor(b.loX/cell)),x1=int(std::floor(b.hiX/cell)),y0=int(std::floor(b.loY/cell)),y1=int(std::floor(b.hiY/cell));entry.x0=x0;entry.x1=x1;entry.y0=y0;entry.y1=y1;
   if(double(x1-x0+1)*(y1-y0+1)>256){entry.broad=true;wide.push_back(i);continue;}
   for(int x=x0;x<=x1;++x)for(int y=y0;y<=y1;++y)cells[key(x,y)].push_back(i);
  }
 }
 std::vector<Json*> query(const Bounds& box) const {
  std::vector<Json*> result;std::vector<unsigned char> seen(entries.size());auto visit=[&](size_t i){if(!seen[i]){seen[i]=1;if(live(*entries[i].part)&&overlap(box,entries[i].box,.0001))result.push_back(entries[i].part);}};auto ordered=[&]{std::sort(result.begin(),result.end(),std::less<Json*>{});return result;};
  if(!std::isfinite(box.loX)||!std::isfinite(box.loY)||!std::isfinite(box.hiX)||!std::isfinite(box.hiY)||std::max({std::abs(box.loX),std::abs(box.loY),std::abs(box.hiX),std::abs(box.hiY)})>1e8){for(size_t i=0;i<entries.size();++i)visit(i);return ordered();}
  int x0=int(std::floor(box.loX/cell)),x1=int(std::floor(box.hiX/cell)),y0=int(std::floor(box.loY/cell)),y1=int(std::floor(box.hiY/cell));
  // Broken-off ships often contain a single small part. A wide angular query
  // must not visit thousands of empty hash cells to find that one entry. Test
  // all bounds when that is less work; the same exact candidate set is sorted
  // into its original order before any contact response.
  double query_cells=double(x1-x0+1)*(y1-y0+1);
  if(query_cells>4096){for(size_t i=0;i<entries.size();++i)visit(i);return ordered();}
  if(query_cells>double(entries.size())){for(size_t i=0;i<entries.size();++i){const auto& e=entries[i];if(e.broad||e.x1>=x0&&x1>=e.x0&&e.y1>=y0&&y1>=e.y0)visit(i);}return ordered();}
  for(auto i:wide)visit(i);for(int x=x0;x<=x1;++x)for(int y=y0;y<=y1;++y){auto found=cells.find(key(x,y));if(found!=cells.end())for(auto i:found->second)visit(i);}return ordered();
 }
};
struct Rigid {State* s=nullptr;Ship* ship=nullptr;Json* fragment=nullptr;double mass=1,inertia=1;Vec2d com;};
Rigid rigid(Ship& s){auto cm=s.stats.value("com",Json::object());return {&s.state,&s,nullptr,std::max(1e-6,number(s.stats,"massKg")),std::max(1e-6,number(s.stats,"inertiaKgM2")),{number(cm,"x"),number(cm,"y")}};}
struct RigidLocalBounds {Bounds box;double radius=0;uint64_t revision=0;bool initialized=false,valid=false;};
bool swept_local_envelope(const Rigid& body,const State& from,const State& to,Vec2d anchor,const RigidLocalBounds& local,Bounds& out,Vec2d shared_displacement){
 if(!local.valid||!std::isfinite(local.radius)||std::max(std::abs(from.theta),std::abs(to.theta))>8*PI)return false;
 for(double value:{from.x,from.y,from.theta,to.x,to.y,to.theta,anchor.x,anchor.y,body.com.x,body.com.y,shared_displacement.x,shared_displacement.y})if(!std::isfinite(value))return false;
 const auto& box=local.box;Vec2d center{(box.loX+box.hiX)/2-body.com.x,(box.loY+box.hiY)/2-body.com.y},half{(box.hiX-box.loX)/2,(box.hiY-box.loY)/2};out=Bounds{};
 for(int endpoint=0;endpoint<2;++endpoint){const auto& pose=endpoint?to:from;const double cosine=std::cos(pose.theta),sine=std::sin(pose.theta);Vec2d shift{(pose.x-anchor.x)*1000,(pose.y-anchor.y)*1000};if(!endpoint)shift=shift+shared_displacement;Vec2d mid{center.x*cosine-center.y*sine+shift.x,center.x*sine+center.y*cosine+shift.y};double x=std::abs(cosine)*half.x+std::abs(sine)*half.y,y=std::abs(sine)*half.x+std::abs(cosine)*half.y;out.loX=std::min(out.loX,mid.x-x);out.hiX=std::max(out.hiX,mid.x+x);out.loY=std::min(out.loY,mid.y-y);out.hiY=std::max(out.hiY,mid.y+y);}
 // Same shortest-angle interpolation and anchor-relative coordinates as CCD.
 // The angular chord enclosure contains every intermediate pose. Extra roundoff
 // covers the union rectangle arithmetic even at large orbital coordinates.
 const double turn=wrap_angle(to.theta-from.theta),rounding=64*std::numeric_limits<double>::epsilon()*(1000*(std::abs(from.x)+std::abs(from.y)+std::abs(to.x)+std::abs(to.y)+std::abs(anchor.x)+std::abs(anchor.y))+local.radius+std::abs(box.loX)+std::abs(box.loY)+std::abs(box.hiX)+std::abs(box.hiY)+std::abs(shared_displacement.x)+std::abs(shared_displacement.y)+1);
 const double pad=local.radius*turn*turn/8+.000001+rounding;out.loX-=pad;out.loY-=pad;out.hiX+=pad;out.hiY+=pad;return true;
}
bool rigid_swept_bounds(const Catalog& catalog,const Ship& ship,const Rigid& body,const State& from,const State& to,Vec2d anchor,RigidLocalBounds& local,Bounds& out,Vec2d shared_displacement={}){
 if(!local.initialized||local.revision!=geometry_pass->geometry_revision){
  local={};local.initialized=true;local.revision=geometry_pass->geometry_revision;local.valid=true;bool populated=false;
  for(const auto& part:ship.parts)if(live(part)){
   const auto& shape=geometry_pass->get(catalog,part);const auto& box=shape.box;
   if(shape.shapes.empty())continue;
   if(!shape.tolerant_axes||!std::isfinite(shape.sat_tolerance)||!std::isfinite(box.loX+box.loY+box.hiX+box.hiY)||box.loX>box.hiX||box.loY>box.hiY){local.valid=false;break;}
   // The accepted facet-margin set can extend beyond an acute corner. Keep
   // its complete miter bound, not just the rendered vertex rectangle.
   const double pad=shape.sat_tolerance+.000001;populated=true;
   local.box.loX=std::min(local.box.loX,box.loX-pad);local.box.loY=std::min(local.box.loY,box.loY-pad);
   local.box.hiX=std::max(local.box.hiX,box.hiX+pad);local.box.hiY=std::max(local.box.hiY,box.hiY+pad);
  }
  local.valid=local.valid&&populated;
  if(local.valid)for(double x:{local.box.loX,local.box.hiX})for(double y:{local.box.loY,local.box.hiY})local.radius=std::max(local.radius,(Vec2d{x,y}-body.com).length());
 }
 return swept_local_envelope(body,from,to,anchor,local,out,shared_displacement);
}
struct RigidPartEnvelope {Json* part=nullptr;Bounds box;bool valid=false;};
std::vector<RigidPartEnvelope> rigid_part_envelopes(const Catalog& catalog,Ship& ship,const Rigid& body,const State& from,const State& to,Vec2d anchor,Vec2d shared_displacement,bool enabled){
 std::vector<RigidPartEnvelope> result;result.reserve(ship.parts.size());
 for(auto& part:ship.parts)if(live(part)){
  result.push_back({&part,{}});if(!enabled)continue;
  const auto& shape=geometry_pass->get(catalog,part);const auto& box=shape.box;
  // Uncertain/degenerate SAT facets retain the exhaustive route. Every valid
  // envelope includes both the actual hull and SAT's accepted corner margin.
  if(!shape.tolerant_axes||!std::isfinite(shape.sat_tolerance)||!std::isfinite(box.loX+box.loY+box.hiX+box.hiY)||box.loX>box.hiX||box.loY>box.hiY)continue;
  const double pad=shape.sat_tolerance+.000001;RigidLocalBounds local;local.box={box.loX-pad,box.loY-pad,box.hiX+pad,box.hiY+pad};local.valid=true;
  for(double x:{local.box.loX,local.box.hiX})for(double y:{local.box.loY,local.box.hiY})local.radius=std::max(local.radius,(Vec2d{x,y}-body.com).length());
  result.back().valid=swept_local_envelope(body,from,to,anchor,local,result.back().box,shared_displacement);
 }
 return result;
}
bool possible_envelope_pair(const RigidPartEnvelope& a,const RigidPartEnvelope& b){
 if(!a.valid||!b.valid||overlap(a.box,b.box,.00005))return true;
 // Preserve bounds-test accounting while avoiding repeated part/JSON lookup,
 // trigonometry and cache-key construction for the numerically rejected pair.
 ++geometry_pass->stats.bounds_tests;++geometry_pass->stats.bounds_rejections;return false;
}
const CollisionGeometry& world_shapes(const Catalog& c,const Json& p,const Rigid& b,const State& state,Vec2d anchor){
 // A body's own anchor-relative hull is requested repeatedly against nearby
 // parts. Reuse only bit-identical pose/COM/anchor inputs within this contact
 // pass. Every impulse or correction naturally invalidates the exact key.
 auto& entry=geometry_pass->get(c,p);
 // The vertices depend on the original subtraction result, not separately on
 // two absolute positions. In particular a body's own anchor gives the same
 // exact zero shift throughout positional correction. Keep signed-zero bits
 // and the original subtract-then-multiply arithmetic in this memo key.
 Vec2d shift{(state.x-anchor.x)*1000,(state.y-anchor.y)*1000};
 const std::array<double,5> input{state.theta,b.com.x,b.com.y,shift.x,shift.y};
 bool finite=true;for(double value:input)if(!std::isfinite(value)){finite=false;break;}
 if(geometry_pass->bounds_enabled&&finite)for(const auto& memo:entry.world_shapes)if(memo.valid&&std::memcmp(input.data(),memo.input.data(),sizeof(input))==0)return memo.shapes;
 auto& memo=entry.world_shapes[entry.next_world_shapes];entry.next_world_shapes^=1;memo.valid=finite;memo.input=input;
 const double cosine=std::cos(state.theta),sine=std::sin(state.theta);
 memo.shapes.resize(entry.shapes.size());for(size_t ring=0;ring<entry.shapes.size();++ring){const auto& source=entry.shapes[ring];auto& output=memo.shapes[ring];output.resize(source.size());for(size_t i=0;i<source.size();++i){auto local=source[i]-b.com;output[i]=Vec2d{local.x*cosine-local.y*sine,local.x*sine+local.y*cosine}+shift;}}
 ++geometry_pass->stats.world_transforms;return memo.shapes;
}
Bounds swept_part_bounds(const Catalog& c,const Json& p,const Rigid& b,const State& from,const State& to,Vec2d anchor){
 auto& entry=geometry_pass->get(c,p);const auto& box=entry.box;
 if(!entry.radius_valid||entry.radius_com.x!=b.com.x||entry.radius_com.y!=b.com.y){entry.radius=0;for(const auto& ring:entry.shapes)for(auto point:ring)entry.radius=std::max(entry.radius,(point-b.com).length());entry.radius_com=b.com;entry.radius_valid=true;}
 // Keep the original anchor-relative arithmetic: translating cached absolute
 // boxes would change cancellation near orbital coordinates. Velocity/time do
 // not enter this pure envelope; from/to already contain the actual poses.
 const std::array<double,10> input{from.x,from.y,from.theta,to.x,to.y,to.theta,b.com.x,b.com.y,anchor.x,anchor.y};
 bool cacheable=true;for(double value:input)if(!std::isfinite(value)){cacheable=false;break;}
 if(cacheable)for(const auto& saved:entry.swept_bounds)if(saved.valid&&std::memcmp(saved.input.data(),input.data(),sizeof(input))==0)return saved.value;
 Vec2d center{(box.loX+box.hiX)/2-b.com.x,(box.loY+box.hiY)/2-b.com.y},half{(box.hiX-box.loX)/2,(box.hiY-box.loY)/2};Bounds out;
 for(const auto* pose:{&from,&to}){double cosine=std::cos(pose->theta),sine=std::sin(pose->theta);Vec2d mid{center.x*cosine-center.y*sine+(pose->x-anchor.x)*1000,center.x*sine+center.y*cosine+(pose->y-anchor.y)*1000};double x=std::abs(cosine)*half.x+std::abs(sine)*half.y,y=std::abs(sine)*half.x+std::abs(cosine)*half.y;out.loX=std::min(out.loX,mid.x-x);out.hiX=std::max(out.hiX,mid.x+x);out.loY=std::min(out.loY,mid.y-y);out.hiY=std::max(out.hiY,mid.y+y);}
 // The solver interpolates translation linearly and the shortest angular arc.
 // Each vertex has |q''| <= R*turn^2, hence chord error <= R*turn^2/8.
 // R includes the component's entire offset from the body's centre of mass.
 double turn=wrap_angle(to.theta-from.theta),pad=entry.radius*turn*turn/8+.000001;
 out.loX-=pad;out.hiX+=pad;out.loY-=pad;out.hiY+=pad;
 if(cacheable){auto& saved=entry.swept_bounds[entry.next_swept_bounds];saved.input=input;saved.value=out;saved.valid=true;entry.next_swept_bounds^=1;}
 return out;
}
std::pair<double,double> swept_projection(const CachedContactGeometry& entry,const Rigid& body,const State& from,const State& to,Vec2d anchor,Vec2d axis){
 const auto& box=entry.box;Vec2d center{(box.loX+box.hiX)/2-body.com.x,(box.loY+box.hiY)/2-body.com.y},half{(box.hiX-box.loX)/2+entry.sat_tolerance,(box.hiY-box.loY)/2+entry.sat_tolerance};double low=1e100,high=-1e100;
 for(const auto* pose:{&from,&to}){double cosine=std::cos(pose->theta),sine=std::sin(pose->theta);Vec2d mid{center.x*cosine-center.y*sine+(pose->x-anchor.x)*1000,center.x*sine+center.y*cosine+(pose->y-anchor.y)*1000};double projected=mid.dot(axis),extent=std::abs(cosine*axis.x+sine*axis.y)*half.x+std::abs(-sine*axis.x+cosine*axis.y)*half.y;low=std::min(low,projected-extent);high=std::max(high,projected+extent);}
 double turn=wrap_angle(to.theta-from.theta),pad=(entry.radius+entry.sat_tolerance)*turn*turn/8+.000001;return {low-pad,high+pad};
}
bool possible_contact(const Catalog& c,const Json& p,const Rigid& a,const State& a0,const State& a1,const Json& q,const Rigid& b,const State& b0,const State& b1,double numerical_margin=0){
 if(!geometry_pass||!geometry_pass->bounds_enabled)return true;auto& stats=geometry_pass->stats;++stats.bounds_tests;Vec2d anchor{a1.x,a1.y};auto aa=swept_part_bounds(c,p,a,a0,a1,anchor),bb=swept_part_bounds(c,q,b,b0,b1,anchor);
 if(!overlap(aa,bb,.00005+numerical_margin)){++stats.bounds_rejections;return false;}
 // World-axis boxes are loose for thin rotating plates. The same conservative
 // arc enclosure can be projected onto their midpoint axes before narrow phase.
 // Axis separation discards only impossible pairs; accepted pairs are untouched.
 if(std::max({std::abs(a0.theta),std::abs(a1.theta),std::abs(b0.theta),std::abs(b1.theta)})<=8*PI){
  const auto& ga=geometry_pass->get(c,p);const auto& gb=geometry_pass->get(c,q);
  // SAT's facet tolerance creates mitered corners, especially for acute shards.
  // Enclose that accepted set too; a mere 50-um radial expansion is insufficient.
  if(!ga.tolerant_axes||!gb.tolerant_axes)return true;
  double rounding=32*std::numeric_limits<double>::epsilon()*(std::abs(a0.x)+std::abs(a0.y)+std::abs(a1.x)+std::abs(a1.y)+std::abs(b0.x)+std::abs(b0.y)+std::abs(b1.x)+std::abs(b1.y)+1)*1000;
  auto separated=[&](const CachedContactGeometry& entry,const State& from,const State& to){double width=entry.box.hiX-entry.box.loX,height=entry.box.hiY-entry.box.loY;if(width<=2*height&&height<=2*width)return false;double middle=from.theta+wrap_angle(to.theta-from.theta)/2;Vec2d direction{std::cos(middle),std::sin(middle)};
   for(auto axis:{direction,Vec2d{-direction.y,direction.x}}){auto x=swept_projection(ga,a,a0,a1,anchor,axis),y=swept_projection(gb,b,b0,b1,anchor,axis);double margin=.00005+numerical_margin+rounding;if(x.second+margin<y.first||y.second+margin<x.first)return true;}return false;};
  if(separated(ga,a0,a1)||separated(gb,b0,b1)){++stats.bounds_rejections;return false;}
 }
 return true;
}
State interpolate(State a,State b,double t){State s=b;s.x=a.x+(b.x-a.x)*t;s.y=a.y+(b.y-a.y)*t;s.theta=a.theta+wrap_angle(b.theta-a.theta)*t;return s;}
bool find_contact(const Catalog& c,const Json& p,const Rigid& a,State sa,const Json& q,const Rigid& b,State sb,SurfaceContact& result){if(!possible_contact(c,p,a,sa,sa,q,b,sb,sb))return false;Vec2d anchor{sa.x,sa.y};const auto& aa=world_shapes(c,p,a,sa,anchor);const auto& bb=world_shapes(c,q,b,sb,anchor);bool found=false;double depth=-1;for(const auto& x:aa){auto ba=bounds(x);for(const auto& y:bb){if(!overlap(ba,bounds(y),.00005))continue;SurfaceContact hit;if(convex_surface_contact(x,y,hit,.00005)&&hit.depth>depth){result=hit;depth=hit.depth;found=true;}}}return found;}
void apply_impulse(Rigid& a,Rigid& b,Vec2d point,Vec2d impulse){Vec2d ra=point,rb=point-Vec2d{(b.s->x-a.s->x)*1000,(b.s->y-a.s->y)*1000};a.s->vx-=impulse.x/a.mass/1000;a.s->vy-=impulse.y/a.mass/1000;b.s->vx+=impulse.x/b.mass/1000;b.s->vy+=impulse.y/b.mass/1000;a.s->omega-=cross(ra,impulse)/a.inertia;b.s->omega+=cross(rb,impulse)/b.inertia;}
struct Response{double closing=0,normal=0,friction=0,energy=0;Vec2d incoming,axis;};
Response respond(Rigid& a,Rigid& b,const SurfaceContact& hit){Response out;Vec2d ra=hit.point,rb=hit.point-Vec2d{(b.s->x-a.s->x)*1000,(b.s->y-a.s->y)*1000},relative=Vec2d{(b.s->vx-a.s->vx)*1000,(b.s->vy-a.s->vy)*1000}+perpendicular(rb)*b.s->omega-perpendicular(ra)*a.s->omega;out.incoming=relative;out.axis=hit.normal;double vn=relative.dot(hit.normal);out.closing=std::max(0.,-vn);double leverA=cross(ra,hit.normal),leverB=cross(rb,hit.normal),inverse=1/a.mass+1/b.mass+leverA*leverA/a.inertia+leverB*leverB/b.inertia;
 if(vn<-.000001){double restitution=out.closing>1?.15:0;out.normal=-(1+restitution)*vn/inverse;out.energy=.5*vn*vn/inverse*(1-restitution*restitution);apply_impulse(a,b,hit.point,hit.normal*out.normal);
  Vec2d tangent=perpendicular(hit.normal);relative=Vec2d{(b.s->vx-a.s->vx)*1000,(b.s->vy-a.s->vy)*1000}+perpendicular(rb)*b.s->omega-perpendicular(ra)*a.s->omega;double ta=cross(ra,tangent),tb=cross(rb,tangent),ti=1/a.mass+1/b.mass+ta*ta/a.inertia+tb*tb/b.inertia,j=-relative.dot(tangent)/ti;out.friction=std::clamp(j,-.45*out.normal,.45*out.normal);apply_impulse(a,b,hit.point,tangent*out.friction);
 }return out;
}
void mark_damage(Simulation& sim,Rigid& a,Json& p,Rigid& b,const SurfaceContact& contact,const Response& response){if(response.closing<=2.5||a.ship&&flight_cheat(sim.settings,*a.ship,"indestructible"))return;double last=number(p,"cppLastCollisionS",-1e100);if(sim.time-last<.04)return;p["cppLastCollisionS"]=sim.time;const auto& d=sim.catalog->definition(p);double amount=std::pow(response.closing-2.5,2)*.4*std::min(2.,b.mass/a.mass);
 Vec2d localHit=rotate(contact.point, -a.s->theta)+a.com-Vec2d{number(p,"x"),number(p,"y")};
 localHit=rotate(localHit,-number(p,"angle"));
 if(flag(p,"mirrored"))localHit.y=-localHit.y;
 const Json point={{"x",localHit.x},{"y",localHit.y}};
 const double hp=std::max(1.,number(d,"hp"));
 bool opened=false;
 const bool section=local_part_damage(*sim.catalog,p,{{"kind","collision"},{"positionLocalM",point},{"timeS",sim.time},{"depositedEnergyJ",response.energy*b.mass/(a.mass+b.mass)},
    {"diameterM",std::min(number(d,"width"),number(d,"height"))*.12}},amount/hp,
    response.closing>50&&response.energy*b.mass/(a.mass+b.mass)>hp*15,&opened);
 if(!section)p["health"]=std::max(0.,number(p,"health",hp)-amount);
 else if(geometry_pass){geometry_pass->shapes.erase(&p);++geometry_pass->geometry_revision;}
 if(is_armor_frame(p)){armor_frame_damage(p,localHit,std::max(.04,response.closing*.005),std::clamp(amount/std::max(1.,number(d,"hp")),.02,1.));p["health"]=std::max(1.,number(p,"health"));if(geometry_pass){geometry_pass->shapes.erase(&p);++geometry_pass->geometry_revision;}}else if(number(p,"health")<=0){p["destroyed"]=true;p["attached"]=false;}
 Vec2d local=rotate(contact.normal,-a.s->theta-number(p,"angle"));auto face=std::abs(local.x)>std::abs(local.y)?(local.x>0?"front":"back"):(local.y>0?"top":"bottom");double energy=response.energy*b.mass/(a.mass+b.mass);Json mass={{"com",{{"x",a.com.x},{"y",a.com.y}}}};auto incoming=response.incoming*(contact.normal.dot(response.axis)>=0?1.:-1.);auto impact=with_impact_kinematics({{"face",face},{"timeS",sim.time},{"kind","collision"},{"depositedEnergyJ",energy},{"diameterM",std::min(number(d,"width"),number(d,"height"))*.12}},*a.s,p,mass,contact.normal,incoming);auto local_point=rotate(contact.point,-a.s->theta)-Vec2d{number(p,"x")-a.com.x,number(p,"y")-a.com.y};local_point=rotate(local_point,-number(p,"angle"));impact["positionLocalM"]=point;if(opened)impact["sectionOpened"]=true;impact["atM"]=(std::string(face)=="front"||std::string(face)=="back")?local_point.y:local_point.x;record_surface_impact(*sim.catalog,p,impact,energy,response.closing>50?energy:0);p["lastDamageKind"]="collision";
}
double linear_contact_fraction(const Catalog& c,const Json& p,const Rigid& a,const State& a0,const State& a1,const Json& q,const Rigid& b,const State& b0,const State& b1){
 if(std::abs(wrap_angle(a1.theta-a0.theta))+std::abs(wrap_angle(b1.theta-b0.theta))>1e-5)return -1;Vec2d anchor{a0.x,a0.y},motion{((b1.x-b0.x)-(a1.x-a0.x))*1000,((b1.y-b0.y)-(a1.y-a0.y))*1000};const auto& aa=world_shapes(c,p,a,a0,anchor);const auto& bb=world_shapes(c,q,b,b0,anchor);double first=2;
 for(const auto& x:aa)for(const auto& y:bb){double enter=0,exit=1;bool possible=true;for(auto ring:{&x,&y})for(size_t i=0;i<ring->size()&&possible;++i){auto edge=(*ring)[(i+1)%ring->size()]-(*ring)[i];if(edge.length()<1e-12)continue;auto n=perpendicular(edge)/edge.length();double amin=1e100,amax=-1e100,bmin=1e100,bmax=-1e100;for(auto v:x){amin=std::min(amin,v.dot(n));amax=std::max(amax,v.dot(n));}for(auto v:y){bmin=std::min(bmin,v.dot(n));bmax=std::max(bmax,v.dot(n));}double speed=motion.dot(n);if(std::abs(speed)<1e-12){if(bmin>amax+.00004||amin>bmax+.00004)possible=false;}else{double lo=(amin-bmax-.00004)/speed,hi=(amax-bmin+.00004)/speed;if(lo>hi)std::swap(lo,hi);enter=std::max(enter,lo);exit=std::min(exit,hi);if(enter>exit||exit<0||enter>1)possible=false;}}if(possible)first=std::min(first,std::clamp(enter,0.,1.));}return first<=1?first:-1;
}
bool swept_contact(const Catalog& c,const Json& p,const Rigid& a,const State& a0,const State& a1,const Json& q,const Rigid& b,const State& b0,const State& b1,double& fraction,SurfaceContact& contact){
 if(!possible_contact(c,p,a,a0,a1,q,b,b0,b1))return false;
 double linear=linear_contact_fraction(c,p,a,a0,a1,q,b,b0,b1);
 if(linear>=0){fraction=linear;return find_contact(c,p,a,interpolate(a0,a1,linear),q,b,interpolate(b0,b1,linear),contact);}
 double rotationA=std::abs(wrap_angle(a1.theta-a0.theta)),rotationB=std::abs(wrap_angle(b1.theta-b0.theta));
 if(rotationA+rotationB<=1e-5)return false;
 double aw,ah,bw,bh;if(geometry_pass){auto& da=geometry_pass->get(c,p);auto& db=geometry_pass->get(c,q);aw=da.width;ah=da.height;bw=db.width;bh=db.height;}else{const auto& da=c.definition(p);const auto& db=c.definition(q);aw=number(da,"width");ah=number(da,"height");bw=number(db,"width");bh=number(db,"height");}
 double feature=std::max(.015,std::min({aw,ah,bw,bh}));
 double travel=std::hypot((b1.x-b0.x)-(a1.x-a0.x),(b1.y-b0.y)-(a1.y-a0.y))*1000,rotation=rotationA*std::hypot(aw,ah)+rotationB*std::hypot(bw,bh);
 int samples=std::clamp(int(std::ceil((travel+rotation)/(.20*feature))),1,1024);
 auto test_sample=[&](int k){double f=double(k)/samples;if(!find_contact(c,p,a,interpolate(a0,a1,f),q,b,interpolate(b0,b1,f),contact))return false;double lo=std::max(0.,double(k-1)/samples),hi=f;
  for(int j=0;j<16&&hi-lo>1e-9;++j){double mid=(lo+hi)/2;SurfaceContact next;if(find_contact(c,p,a,interpolate(a0,a1,mid),q,b,interpolate(b0,b1,mid),next)){hi=mid;contact=next;}else lo=mid;}
  fraction=hi;return true;
 };
 if(!geometry_pass||!geometry_pass->bounds_enabled||samples<16||std::max({std::abs(a0.theta),std::abs(a1.theta),std::abs(b0.theta),std::abs(b1.theta)})>8*PI){for(int k=0;k<=samples;++k)if(test_sample(k))return true;return false;}
 // Search the original discrete sample grid in exactly its former order.
 // A rejected interval encloses every interpolated pose and therefore cannot
 // contain a successful old narrow-phase sample. No time or sample quota is used.
 std::array<std::pair<int,int>,12> pending;size_t count=1;pending[0]={0,samples};
 const double coordinates=std::abs(a0.x)+std::abs(a0.y)+std::abs(a1.x)+std::abs(a1.y)+std::abs(b0.x)+std::abs(b0.y)+std::abs(b1.x)+std::abs(b1.y)+1;
 const double roundoff=32*std::numeric_limits<double>::epsilon()*coordinates*1000;
 while(count){auto interval=pending[--count];int first=interval.first,last=interval.second;
  if(last>first){double from=double(first)/samples,to=double(last)/samples;++geometry_pass->stats.temporal_bounds_tests;
   if(!possible_contact(c,p,a,interpolate(a0,a1,from),interpolate(a0,a1,to),q,b,interpolate(b0,b1,from),interpolate(b0,b1,to),roundoff)){++geometry_pass->stats.temporal_bounds_rejections;continue;}}
  if(last-first<8){for(int k=first;k<=last;++k)if(test_sample(k))return true;continue;}
  int middle=first+(last-first)/2;pending[count++]={middle+1,last};pending[count++]={first,middle};
 }
 return false;
}
bool solve_pair(Simulation& sim,Rigid a,Json& p,Rigid b,Json& q,const State& beforeA,const State& beforeB,double dt,bool sweep,const SurfaceContact* selected=nullptr,double selected_fraction=1,Response* primary_response=nullptr){SurfaceContact contact;bool collision=false;double fraction=1;State endA=*a.s,endB=*b.s;
 // Selection has just evaluated these same unchanged endpoint poses. Reuse
 // that exact result instead of repeating the full swept search before impact.
 if(selected){contact=*selected;fraction=selected_fraction;collision=true;if(sweep&&dt>0){*a.s=interpolate(beforeA,endA,fraction);*b.s=interpolate(beforeB,endB,fraction);}}
 else if(sweep&&dt>0&&swept_contact(*sim.catalog,p,a,beforeA,endA,q,b,beforeB,endB,fraction,contact)){*a.s=interpolate(beforeA,endA,fraction);*b.s=interpolate(beforeB,endB,fraction);collision=true;}
 if(!collision)collision=find_contact(*sim.catalog,p,a,*a.s,q,b,*b.s,contact);if(!collision)return false;
 auto response=respond(a,b,contact);if(primary_response)*primary_response=response;mark_damage(sim,a,p,b,contact,response);auto reverse=contact;reverse.normal=reverse.normal*-1;reverse.point=contact.point-Vec2d{(b.s->x-a.s->x)*1000,(b.s->y-a.s->y)*1000};mark_damage(sim,b,q,a,reverse,response);
 if(a.ship&&response.normal>0){a.ship->runtime["lastCollisionImpulseNs"]=response.normal;a.ship->runtime["lastCollisionFrictionNs"]=response.friction;}if(b.ship&&response.normal>0){b.ship->runtime["lastCollisionImpulseNs"]=response.normal;b.ship->runtime["lastCollisionFrictionNs"]=response.friction;}
 if(sweep&&fraction<1){double left=dt*(1-fraction);if(response.normal>0){a.s->x+=a.s->vx*left;a.s->y+=a.s->vy*left;b.s->x+=b.s->vx*left;b.s->y+=b.s->vy*left;a.s->theta=wrap_angle(a.s->theta+a.s->omega*left);b.s->theta=wrap_angle(b.s->theta+b.s->omega*left);}else{*a.s=endA;*b.s=endB;}}
 // SAT normal is the minimum translation axis, never the centre-to-centre ray.
 for(int k=0;k<12;++k){if(!find_contact(*sim.catalog,p,a,*a.s,q,b,*b.s,contact)||contact.depth<=.00001)break;double correction=contact.depth+.00002,total=a.mass+b.mass;a.s->x-=contact.normal.x*correction*b.mass/total/1000;a.s->y-=contact.normal.y*correction*b.mass/total/1000;b.s->x+=contact.normal.x*correction*a.mass/total/1000;b.s->y+=contact.normal.y*correction*a.mass/total/1000;respond(a,b,contact);}
 if(a.fragment)(*a.fragment)["hitUntil"]=std::max(sim.time,a.s->t)+.04;if(b.fragment)(*b.fragment)["hitUntil"]=std::max(sim.time,b.s->t)+.04;return true;
}
void retire_fragment_collision(Json& piece){
 piece["cppDebrisCollisionDisabled"]=true;
 const double deadline=std::max(0.,number(piece,"age"))+.35;
 piece["cppDebrisRetireAtAgeS"]=std::min(deadline,number(piece,"cppDebrisRetireAtAgeS",deadline));
}
}
CollisionRing collision_convex_hull(CollisionRing p){std::sort(p.begin(),p.end(),[](auto a,auto b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});p.erase(std::unique(p.begin(),p.end(),[](auto a,auto b){return (a-b).length()<1e-10;}),p.end());if(p.size()<3)return p;CollisionRing out;for(auto v:p){while(out.size()>1&&cross(out.back()-out[out.size()-2],v-out.back())<=1e-12)out.pop_back();out.push_back(v);}size_t low=out.size();for(auto i=p.rbegin()+1;i!=p.rend();++i){while(out.size()>low&&cross(out.back()-out[out.size()-2],*i-out.back())<=1e-12)out.pop_back();out.push_back(*i);}out.pop_back();return out;}
CollisionRing clip_convex_halfplane(const CollisionRing& p,Vec2d n,double limit){CollisionRing out;if(p.empty())return out;for(size_t i=0;i<p.size();++i){auto a=p[i],b=p[(i+1)%p.size()];double x=n.dot(a)-limit,y=n.dot(b)-limit;if(x<=1e-10)out.push_back(a);if((x<=0)!=(y<=0))out.push_back(a+(b-a)*(x/(x-y)));}return out;}
double polygon_area(const CollisionRing& p){double s=0;for(size_t i=0;i<p.size();++i)s+=cross(p[i],p[(i+1)%p.size()]);return std::abs(s)/2;}
Vec2d polygon_centroid(const CollisionRing& p){double area=0;Vec2d sum;for(size_t i=0;i<p.size();++i){auto a=p[i],b=p[(i+1)%p.size()];double q=cross(a,b);area+=q;sum=sum+(a+b)*q;}return std::abs(area)>1e-12?sum/(3*area):Vec2d{};}
bool convex_surface_contact(const CollisionRing& a,const CollisionRing& b,SurfaceContact& out,double margin){if(a.size()<3||b.size()<3)return false;double depth=1e100;Vec2d normal;auto ca=polygon_centroid(a),cb=polygon_centroid(b);for(auto poly:{&a,&b})for(size_t i=0;i<poly->size();++i){auto edge=(*poly)[(i+1)%poly->size()]-(*poly)[i];double length=edge.length();if(length<1e-12)continue;auto n=perpendicular(edge)/length;double loA=1e100,hiA=-1e100,loB=1e100,hiB=-1e100;for(auto p:a){double v=p.dot(n);loA=std::min(loA,v);hiA=std::max(hiA,v);}for(auto p:b){double v=p.dot(n);loB=std::min(loB,v);hiB=std::max(hiB,v);}double overlap=std::min(hiA-loB,hiB-loA);if(overlap< -margin)return false;if(overlap<depth){depth=overlap;if((cb-ca).dot(n)<0)n=n*-1;normal=n;}}
 Vec2d tangent=perpendicular(normal);double faceA=-1e100,faceB=1e100;for(auto p:a)faceA=std::max(faceA,p.dot(normal));for(auto p:b)faceB=std::min(faceB,p.dot(normal));double a0=1e100,a1=-1e100,b0=1e100,b1=-1e100;for(auto p:a)if(faceA-p.dot(normal)<.0005){a0=std::min(a0,p.dot(tangent));a1=std::max(a1,p.dot(tangent));}for(auto p:b)if(p.dot(normal)-faceB<.0005){b0=std::min(b0,p.dot(tangent));b1=std::max(b1,p.dot(tangent));}double lo=std::max(a0,b0),hi=std::min(a1,b1),along=lo<=hi?(lo+hi)/2:((a0+a1+b0+b1)/4);out={normal,normal*((faceA+faceB)/2)+tangent*along,std::max(0.,depth)};return true;
}
static CollisionGeometry reactor_geometry(const Json& definition,bool simple){
    // The input coordinates are the measured, nontransparent reference pixels.
    // Decorative bands and short necks join their own vessel's hull; the 100 kWe
    // bank retains three distinct curved top vessels instead of a giant box.
    const int variant=int(number(definition,"reactorVisualVariant",40));
    const double left=variant==40?840:517,top=variant==40?1288:variant==100?491:99;
    const double width=variant==40?368:1014,height=1906-top;
    const double sx=number(definition,"width")/width,sy=number(definition,"height")/height;
    auto local=[&](Vec2d p){return Vec2d{(p.x-left-width/2)*sx,(top+height/2-p.y)*sy};};
    auto vessel=[&](double x0,double y0,double x1,double y1,double cap){CollisionRing ring;double cx=(x0+x1)/2,rx=(x1-x0)/2;for(int i=0;i<=24;++i){double a=PI+PI*i/24;ring.push_back({cx+rx*std::cos(a),y0+cap+cap*std::sin(a)});}for(int i=0;i<=24;++i){double a=PI*i/24;ring.push_back({cx+rx*std::cos(a),y1-cap+cap*std::sin(a)});}return ring;};
    auto append_box=[](CollisionRing& ring,double x0,double y0,double x1,double y1){for(auto p:box(x0,y0,x1,y1))ring.push_back(p);};
    auto finish=[&](CollisionRing ring,int budget){for(auto& p:ring)p=local(p);return simple?medium_collision_hull(ring,budget):collision_convex_hull(ring);};
    CollisionGeometry out;CollisionRing main;
    if(variant==40){main=vessel(857,1316,1191,1874,80);append_box(main,840,1399,1208,1452);append_box(main,840,1742,1208,1794);append_box(main,927,1288,1121,1317);append_box(main,927,1873,1121,1906);}
    else{main=vessel(529,variant==100?965:134,1519,1874,245);append_box(main,517,variant==100?1220:386,1531,variant==100?1263:429);append_box(main,517,1580,1531,1621);append_box(main,926,1870,1123,1906);if(variant!=100)append_box(main,927,99,1121,135);}
    out.push_back(finish(std::move(main),16));
    if(variant==100){const double xs[3][2]={{663,967},{878,1173},{1087,1390}};for(int i=0;i<3;++i){auto upper=vessel(xs[i][0],503,xs[i][1],993,74);const double x0=i==0?641:xs[i][0],x1=i==2?1407:xs[i][1];append_box(upper,x0,597,x1,627);append_box(upper,x0,867,x1,900);if(i==1)append_box(upper,927,491,1121,521);out.push_back(finish(std::move(upper),8));}}
    return out;
}
static CollisionGeometry part_geometry(const Catalog& c,const Json& p,bool armor,int mode,const Json* prepared_definition){const bool simple=mode==0;const auto& d=prepared_definition?*prepared_definition:c.definition(p);
 // Keep the original six-decimal angle strings and optional JSON payloads.
 // Typed identity fields avoid allocating and comparing a combined address key.
 using GeometryKey=std::tuple<uintptr_t,uint64_t,uintptr_t,std::array<std::string,3>,bool,int,std::string>;
 std::array<std::string,3> angles{std::to_string(number(p,"gunAimAngle")),std::to_string(number(p,"infraredAimAngle",is_infrared_optical_definition(d)?infrared_rest_aim(d):0.)),std::to_string(number(p,"laserAimAngle",number(d,"laserRestAngleDeg")*PI/180))};
 std::string payload;for(auto f:{"fragmentPolygon","tankShell","tankShellSupport","cppTrussDamage","cppTrussSpans","cppFusionRings","cppFusionModules"}){auto value=p.find(f);if(value!=p.end())payload+=value->dump();}
 if(is_vls_definition(d))for(auto f:{"vlsHatchFractions","vlsHatchFraction"}){auto value=p.find(f);if(value!=p.end())payload+="|"+std::string(f)+"="+value->dump();}
 GeometryKey key{reinterpret_cast<uintptr_t>(&c),c.definition_epoch(),reinterpret_cast<uintptr_t>(&d),std::move(angles),armor,mode,std::move(payload)};
 thread_local std::map<GeometryKey,CollisionGeometry> cache;CollisionGeometry out;auto found=cache.find(key);if(found!=cache.end())out=found->second;else{
 double w=number(d,"width"),h=number(d,"height"),cy=number(d,"centerOffsetY");
 auto category=text(d,"category");auto shape=text(d,"shape");
 if(is_armor_frame(p))out=armor_frame_geometry(p,armor);
 else if(flag(p,"cppFragment")&&p.contains("fragmentPolygon")){CollisionRing ring;for(auto v:p["fragmentPolygon"])ring.push_back({number(v,"x"),number(v,"y")});out.push_back(collision_convex_hull(ring));}
 else if(is_radar_definition(d))out=radar_collision_geometry(d);
 else if(is_infrared_optical_definition(d))out=infrared_collision_geometry(d,number(p,"infraredAimAngle",infrared_rest_aim(d)));
 else if(is_laser_definition(d))out=laser_collision_geometry(d,number(p,"laserAimAngle",number(d,"laserRestAngleDeg")*PI/180));
 else if(is_rcs_definition(d))out=rcs_geometry(d).collision;
 else if(is_battery_definition(d))out=battery_collision_geometry(d);
 else if(is_rtg_definition(d))out=rtg_collision_geometry(d);
 else if(is_vls_definition(d))out=vls_collision_geometry(d,p);
 else if(text(d,"generatorKind")=="fission")out=reactor_geometry(d,simple);
 else if(shape=="capsule"){
     auto body=capsule(w,h,category=="crew",24);
     if(simple){if(category=="tank"){double neck=std::min(h*.036,w*.045);for(double sign:{-1.,1.})for(auto q:box(w/2-neck*1.5,-h*.10,w/2,h*.10)){q.x*=sign;body.push_back(q);}}out.push_back(medium_collision_hull(body,16));}
     else{out.push_back(std::move(body));if(category=="tank"){double neck=std::min(h*.036,w*.045);out.push_back(box(-w/2,-h*.10,-w/2+neck*1.5,h*.10));out.push_back(box(w/2-neck*1.5,-h*.10,w/2,h*.10));}}
 }
 else if(d.contains("sphereVariant"))out.push_back(ellipse(0,0,w/2,h/2,64));
 else if(d.contains("fusionVariant"))out=(p.contains("cppFusionModules")||p.contains("cppFusionRings"))?fusion_remaining(p,d):fusion_engine_geometry(d);
 else if(is_ntr_definition(d))out=ntr_geometry(d).collision;
 else if(is_chemical_engine_definition(d))out=chemical_engine_collision_geometry(d,!simple);
 else if(category=="engine"){out.push_back({{-w/2,-h*.46},{-w*.04,-h*.12},{-w*.04,h*.12},{-w/2,h*.46}});out.push_back(simple?medium_ellipse(w*.015,0,w*.12,h*.15,24):ellipse(w*.015,0,w*.12,h*.15,24));out.push_back(box(w*.10,-h*.34,w*.5,h*.34));}
 else if(number(d,"panelAreaM2")>0){int count=std::clamp(int(number(d,"panelCount",1)),1,32);double pitch=h/count,width=number(d,"designWidth",w);if(simple)out.push_back(box(-width*.44,cy-h/2+pitch*.015,width*.44,cy+h/2-pitch*.015));else for(int i=0;i<count;++i){double y=cy-h/2+(i+.5)*pitch;out.push_back(box(-width*.44,y-pitch*.485,width*.44,y+pitch*.485));}if(mode==2)for(double sign:{-1.,1.}){double rail=std::min(.08,width*.045);out.push_back(box(sign*(width/2-rail/2)-rail/2,cy-h/2,sign*(width/2-rail/2)+rail/2,cy-h/2+std::min(number(d,"designHeight",h)*.5,h)));}}
 else if(is_ciws_definition(d))out=ciws_collision_geometry(d,number(p,"gunAimAngle"));
 else if(simple&&d.contains("gunId")){
     out.push_back(box(-w*.30,-h*.43,w*.30,-h*.27));out.push_back(box(-w*.18,-h*.30,w*.18,h*.05));
     auto turret=box(-w*.35,-h*.25,w*.13,h*.40);auto barrel=box(w*.07,-h*.065,w*.55,h*.065);
     for(auto* ring:{&turret,&barrel}){for(auto& q:*ring)q=rotate(q,number(p,"gunAimAngle"));out.push_back(std::move(*ring));}
 }
 else if(d.contains("gunId")){out.push_back(box(-w*.30,-h*.43,w*.30,-h*.27));CollisionRing turret=box(-w*.35,-h*.25,w*.55,h*.40);for(auto& v:turret)v=rotate(v,number(p,"gunAimAngle"));out.push_back(turret);}
 else if(d.contains("infraredId")){out.push_back(box(-w*.30,-h*.48,w*.30,-h*.35));CollisionRing turret=box(-w*.36,-h*.31,w*.405,h*.37);for(auto& v:turret)v=rotate(v,number(p,"infraredAimAngle"));out.push_back(turret);}
 else if(text(d,"separationMode")=="radial"){
     const int half=int(number(p,"separationHalf"));
     const double full=half?h*2:h;
     for(const auto& bar:saddle_members(w,full)){
         const auto axis=bar.b-bar.a;
         const auto n=Vec2d{-axis.y,axis.x}*(.5*bar.gauge/axis.length());
         for(int side:{-1,1}){
             if(half&&side!=half)continue;
             auto at=[&](Vec2d v){return Vec2d{v.x,v.y*side-half*full*.25};};
             CollisionRing ring{at(bar.a-n),at(bar.b-n),at(bar.b+n),at(bar.a+n)};
             if(side<0)std::reverse(ring.begin(),ring.end());
             out.push_back(std::move(ring));
         }
     }
 }
 else if(d.contains("trussVariant"))out=truss_polygons(p,w,h);
 else if(category=="structure"&&number(d,"plateDepthM")>0)out.push_back(box(-w*.46,cy-h*.48,w*.46,cy+h*.48));
 else if(shape=="circle")out.push_back(simple?medium_ellipse(0,cy,w/2,h/2):ellipse(0,cy,w/2,h/2));else out.push_back(box(-w/2,cy-h/2,w/2,cy+h/2));
 // The frame is part of the tank, including when callers exclude armor. Keep
 // the four beams separate so the rounded body/frame corners remain hollow.
 if((category=="tank"&&flag(p,"tankFrame")||category=="crew"&&crew_has_frame(p))&&!flag(p,"cppFragment")){double t=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM");if(t>0){out.push_back(box(-w/2-t,h/2,w/2+t,h/2+t));out.push_back(box(-w/2-t,-h/2-t,w/2+t,-h/2));out.push_back(box(-w/2-t,-h/2,-w/2,h/2));out.push_back(box(w/2,-h/2,w/2+t,h/2));}}
 if(armor&&!flag(p,"cppFragment")&&!is_armor_frame(p)){double offset=!flag(d,"armorSideOnly")?number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM"):0;for(const auto& layer:p.value("armor",Json::array())){double inner=offset+number(layer,"gapMm")/1000,outer=inner+number(layer,"thicknessMm")/1000;if(flag(d,"armorSideOnly")){CollisionRing profile;for(auto q:p.value("tankShell",Json::array()))profile.push_back({number(q,"x"),number(q,"r")});if(profile.size()<2){double frame=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM");if(frame>0)profile={{-w/2-frame,h/2+frame},{w/2+frame,h/2+frame}};else{double cap=category=="crew"?std::min(w*.22,h*.35):category=="tank"?std::min(h*.28,w*.45):0;profile={{-w/2+cap,h/2},{w/2-cap,h/2}};}}for(size_t i=1;i<profile.size();++i)for(double side:{-1.,1.}){auto a=profile[i-1],b=profile[i];out.push_back(collision_convex_hull({{a.x,side*(a.y+inner)},{b.x,side*(b.y+inner)},{b.x,side*(b.y+outer)},{a.x,side*(a.y+outer)}}));}}else{out.push_back(box(-w/2-outer,cy+h/2+inner,w/2+outer,cy+h/2+outer));out.push_back(box(-w/2-outer,cy-h/2-outer,w/2+outer,cy-h/2-inner));out.push_back(box(-w/2-outer,cy-h/2-inner,-w/2-inner,cy+h/2+inner));out.push_back(box(w/2+inner,cy-h/2-inner,w/2+outer,cy+h/2+inner));}offset=outer;}}
 if(mode==2){CollisionRing all;for(const auto& ring:out)all.insert(all.end(),ring.begin(),ring.end());out={collision_convex_hull(std::move(all))};}
 if(cache.size()>=2048)cache.clear();cache[key]=out;
 }
 if(!out.empty()){const bool mirrored=flag(p,"mirrored")&&!flag(p,"cppFragment");const double angle=number(p,"angle"),cosine=std::cos(angle),sine=std::sin(angle);const Vec2d origin{number(p,"x"),number(p,"y")};
  // Authored pose is immutable throughout this transform. Read it once and
  // reuse the same trigonometric values for every vertex, with rotate()'s
  // original operation order and without changing any polygon or sample.
  for(auto& ring:out)for(auto& q:ring){if(mirrored)q.y=-q.y;q=Vec2d{q.x*cosine-q.y*sine,q.x*sine+q.y*cosine}+origin;}
 }return out;
}
CollisionGeometry part_collision_geometry(const Catalog& c,const Json& p,bool armor){return part_geometry(c,p,armor,0);}
CollisionGeometry part_surface_geometry(const Catalog& c,const Json& p,bool armor){return part_geometry(c,p,armor,1);}
CollisionGeometry part_extent_hull(const Catalog& c,const Json& p,bool armor){return part_geometry(c,p,armor,2);}
void resolve_rigid_body_contacts(Simulation& sim,const std::map<std::string,State>& before,double dt,bool spatial_index){
 ContactPassGuard pass(spatial_index,rigid_pass_stats,flag(sim.settings,"profileCombatSystems"));
 struct BodyState {Rigid body;State before;double radius;bool nonpositive_mass;};std::vector<BodyState> bodies;bodies.reserve(sim.ships.size());
 for(auto& ship:sim.ships){auto found=before.find(ship.id);bodies.push_back({rigid(ship),found==before.end()?ship.state:found->second,number(ship.stats,"collisionRadius",number(ship.stats,"radius")),number(ship.stats,"massKg")<=0});}
 std::vector<RigidLocalBounds> body_bounds(sim.ships.size());
 // Component order must never select a harmless resting contact ahead of an
 // actual overlap. Query the whole hull before applying one bounded response.
 for(int iteration=0;iteration<12;++iteration){bool any=false;
  for(size_t i=0;i<sim.ships.size();++i)for(size_t j=i+1;j<sim.ships.size();++j){auto& a=sim.ships[i];auto& b=sim.ships[j];if(a.crashed||b.crashed||bodies[i].nonpositive_mass||bodies[j].nonpositive_mass)continue;
   auto ra=bodies[i].body,rb=bodies[j].body;State ba=bodies[i].before,bb=bodies[j].before;
   double radius=bodies[i].radius+bodies[j].radius,travel=iteration==0?std::hypot((b.state.x-bb.x)-(a.state.x-ba.x),(b.state.y-bb.y)-(a.state.y-ba.y))*1000:0;
   if(std::hypot(b.state.x-a.state.x,b.state.y-a.state.y)*1000>radius+travel+.01)continue;
   if(spatial_index){++pass.cache.stats.body_queries;Bounds aa,bbounds;Vec2d anchor{a.state.x,a.state.y};const bool swept=iteration==0&&dt>0;const Vec2d shared=swept?Vec2d{(a.state.x-ba.x)*1000,(a.state.y-ba.y)*1000}:Vec2d{};
    // A common linear translation cannot create a contact. Remove A's orbital
    // displacement from both envelopes, keeping relative motion and rotations.
    if(rigid_swept_bounds(*sim.catalog,a,ra,swept?ba:a.state,a.state,anchor,body_bounds[i],aa,shared)&&rigid_swept_bounds(*sim.catalog,b,rb,swept?bb:b.state,b.state,anchor,body_bounds[j],bbounds,shared)&&!overlap(aa,bbounds,.00005))continue;
    ++pass.cache.stats.body_candidates;
   }
   std::vector<RigidPartEnvelope> a_parts,b_parts;
   {ContactTimer timer(pass.cache.profile?&pass.cache.stats.body_query_ms:nullptr);const bool swept=iteration==0&&dt>0;const Vec2d anchor{a.state.x,a.state.y},shared=swept?Vec2d{(a.state.x-ba.x)*1000,(a.state.y-ba.y)*1000}:Vec2d{};
    a_parts=rigid_part_envelopes(*sim.catalog,a,ra,swept?ba:a.state,a.state,anchor,shared,spatial_index);
    b_parts=rigid_part_envelopes(*sim.catalog,b,rb,swept?bb:b.state,b.state,anchor,shared,spatial_index);
   }
   // No response occurs during selection, so these envelopes cover every
   // candidate's unchanged pose. Preserve original p/q order and tie-breaking.
   ContactTimer narrow_timer(pass.cache.profile?&pass.cache.stats.narrow_ms:nullptr);
   Json* pa=nullptr;Json* pb=nullptr;SurfaceContact selected_contact;double deepest=-1,earliest=2;bool use_sweep=false;
   if(iteration==0&&dt>0)for(const auto& pp:a_parts)for(const auto& qq:b_parts){if(!possible_envelope_pair(pp,qq))continue;auto& p=*pp.part;auto& q=*qq.part;double fraction;SurfaceContact contact;
    if(swept_contact(*sim.catalog,p,ra,ba,a.state,q,rb,bb,b.state,fraction,contact)&&(fraction<earliest-1e-9||std::abs(fraction-earliest)<=1e-9&&contact.depth>deepest)){earliest=fraction;deepest=contact.depth;pa=&p;pb=&q;selected_contact=contact;use_sweep=true;}
   }
   if(!pa)for(const auto& pp:a_parts)for(const auto& qq:b_parts){if(!possible_envelope_pair(pp,qq))continue;auto& p=*pp.part;auto& q=*qq.part;SurfaceContact contact;if(!find_contact(*sim.catalog,p,ra,a.state,q,rb,b.state,contact))continue;
    auto relative=Vec2d{(b.state.vx-a.state.vx)*1000,(b.state.vy-a.state.vy)*1000}+perpendicular(contact.point-Vec2d{(b.state.x-a.state.x)*1000,(b.state.y-a.state.y)*1000})*b.state.omega-perpendicular(contact.point)*a.state.omega;
    if(contact.depth>deepest&&(contact.depth>.00001||relative.dot(contact.normal)<-.000001)){deepest=contact.depth;pa=&p;pb=&q;selected_contact=contact;}
   }
   if(pa&&solve_pair(sim,ra,*pa,rb,*pb,ba,bb,use_sweep?dt:0,use_sweep,spatial_index?&selected_contact:nullptr,use_sweep?earliest:1))any=true;
  }
  if(!any)break;
 }
}
void resolve_fragment_contacts(Simulation& sim,const std::map<std::string,State>& before,double dt,bool spatial_index){
 ContactPassGuard pass(spatial_index,fragment_pass_stats,flag(sim.settings,"profileCombatSystems"));
 const bool benchmark_contacts=sim.settings.contains("fragmentBenchmark")||sim.settings.contains("hullFragmentBenchmark");
 fragment_stats={};
 struct IndexedBody {Ship* ship;Rigid body;State before;double radius;FragmentPartIndex index;
  IndexedBody(const Catalog& catalog,Ship& hull,const State& previous):ship(&hull),body(rigid(hull)),before(previous),radius(number(hull.stats,"collisionRadius",number(hull.stats,"radius"))),index(catalog,hull){}
 };
 std::vector<IndexedBody> bodies;bodies.reserve(sim.ships.size());
 for(auto& ship:sim.ships)if(!ship.crashed&&number(ship.stats,"massKg")>0){auto found=before.find(ship.id);bodies.emplace_back(*sim.catalog,ship,found==before.end()?ship.state:found->second);}
 // Subtract a common displacement before applying the triangle inequality:
 // |fragmentDisp - shipDisp| <= |fragmentDisp - common| + |shipDisp - common|.
 // Fleet members and nearby debris share orbital translation. Enclosing each
 // absolute displacement independently otherwise inflates metre-scale hulls
 // by hundreds of metres, while this Galilean shift retains every old circle
 // candidate. The original relative-travel gate below remains unchanged.
 Vec2d common_displacement;
 if(!bodies.empty()){const auto& first=bodies.front();common_displacement={first.ship->state.x-first.before.x,first.ship->state.y-first.before.y};}
 auto relative_travel=[&](const State& endpoint,const State& start){
  double x=endpoint.x-start.x,y=endpoint.y-start.y;
  // Bound subtraction and norm rounding in metres. Include original world
  // coordinates so cancellation at large finite origins cannot narrow a leaf.
  double roundoff=64*std::numeric_limits<double>::epsilon()*(std::abs(endpoint.x)+std::abs(endpoint.y)+std::abs(start.x)+std::abs(start.y)+std::abs(common_displacement.x)+std::abs(common_displacement.y)+1)*1000;
  return std::hypot(x-common_displacement.x,y-common_displacement.y)*1000+roundoff;
 };
 auto body_envelope=[&](const IndexedBody& body){const auto& state=body.ship->state;double travel=relative_travel(state,body.before);double radius=body.radius>=0?(body.radius+travel+.001)/3:std::numeric_limits<double>::quiet_NaN();return ProjectileBroadphaseBody{{state.x,state.y,0,0,0,0,0},radius,true};};
 std::unique_ptr<ProjectileBroadphase> body_index;
 if(spatial_index){std::vector<ProjectileBroadphaseBody> envelopes;envelopes.reserve(bodies.size());for(const auto& body:bodies)envelopes.push_back(body_envelope(body));body_index=std::make_unique<ProjectileBroadphase>(envelopes,0,0);}
 std::vector<size_t> candidate_bodies;candidate_bodies.reserve(bodies.size());
 Json local;
 for(auto& piece:sim.debris){
  if(flag(piece,"destroyed")||flag(piece,"cppDebrisCollisionDisabled")||number(piece,"cppContactSolvedTimeS",-1e100)==sim.time)continue;
  const bool finite_fragment=flag(piece,"cppFragment");
  if(finite_fragment&&number(piece,"cppDebrisContactCount")>=3){retire_fragment_collision(piece);continue;}
  ++fragment_stats.fragments;
  piece["cppContactSolvedTimeS"]=sim.time;const auto source=piece.find("s");State state=state_from_json(source==piece.end()?piece:*source),old=state;old.x-=state.vx*dt;old.y-=state.vy*dt;old.theta-=state.omega*dt;
  double mass,radius;if(flag(piece,"cppFragment")){mass=number(piece,"fragmentMassKg");radius=number(piece,"fragmentRadiusM");}else{const auto& def=sim.catalog->definition(piece);mass=number(def,"dryMassKg")+number(piece,"fuelKg");radius=std::hypot(number(def,"width"),number(def,"height"))/2;}
  Rigid rb{&state,nullptr,&piece,std::max(1e-6,mass),std::max(1e-6,number(piece,"fragmentInertiaKgM2",mass*radius*radius/2)),{}};bool local_ready=false;
  // The next fragment reuses this stack address with a different authored hull.
  pass.cache.shapes.erase(&local);
  // A resting face on the first component must not hide a second component
  // penetrating the fragment. Query all candidate hulls before each response.
  for(int iteration=0;iteration<12&&(!local_ready||!flag(local,"destroyed"));++iteration){
   Ship* selected_ship=nullptr;Json* selected_part=nullptr;State selected_before;SurfaceContact selected_contact;size_t selected_body=0;double earliest=2,deepest=-1;bool use_sweep=false;
   State endpoint{state.x,state.y,0,0,0,0,0};double travel_radius=radius+(iteration==0?relative_travel(state,old):0)+.011;
   bool indexed;{ContactTimer timer(pass.cache.profile?&pass.cache.stats.body_query_ms:nullptr);indexed=body_index&&body_index->query(endpoint,endpoint,travel_radius,candidate_bodies);if(!indexed){candidate_bodies.resize(bodies.size());for(size_t i=0;i<bodies.size();++i)candidate_bodies[i]=i;}}
   for(size_t body_number:candidate_bodies){auto& stored=bodies[body_number];auto& ship=*stored.ship;auto ra=stored.body;State ba=stored.before;
    double travel=iteration==0?std::hypot((state.x-old.x)-(ship.state.x-ba.x),(state.y-old.y)-(ship.state.y-ba.y))*1000:0;
    if(std::hypot(state.x-ship.state.x,state.y-ship.state.y)*1000>stored.radius+radius+travel+.01)continue;
    auto& index=stored.index;index.build(*sim.catalog);
    auto center0=rotate(Vec2d{(old.x-ba.x)*1000,(old.y-ba.y)*1000},-ba.theta),center1=rotate(Vec2d{(state.x-ship.state.x)*1000,(state.y-ship.state.y)*1000},-ship.state.theta);
    double rotation=iteration==0?std::max(std::abs(wrap_angle(ship.state.theta-ba.theta)),std::max(std::abs(ba.omega),std::abs(ship.state.omega))*dt):0;
    if(iteration>0)center0=center1;double pad=radius+.0001+std::max(center0.length(),center1.length())*std::min(2.,rotation);
    Bounds query{std::min(center0.x,center1.x)+ra.com.x-pad,std::min(center0.y,center1.y)+ra.com.y-pad,std::max(center0.x,center1.x)+ra.com.x+pad,std::max(center0.y,center1.y)+ra.com.y+pad};
    ++fragment_stats.grid_queries;fragment_stats.possible_part_pairs+=index.entries.size();std::vector<Json*> candidates;if(spatial_index)candidates=index.query(query);else for(auto& entry:index.entries)if(live(*entry.part))candidates.push_back(entry.part);fragment_stats.candidate_part_pairs+=candidates.size();
    if(!candidates.empty()&&!local_ready){
     ContactTimer timer(pass.cache.profile?&pass.cache.stats.local_copy_ms:nullptr);
     // Contact geometry and damage read the fragment's own authored/runtime
     // fields. Its original unbroken artwork/history is used only by rendering
     // and is never read by this contact working copy. Retain that large tree
     // untouched on the real piece instead of cloning it for each contact pass.
     if(!spatial_index)local=piece;else if(piece.is_object())reuse_json_storage(local,piece,"fragmentSource");else{local=Json::object();auto& fields=local.get_ref<Json::object_t&>();for(const auto& field:piece.items())if(field.key()!="fragmentSource")fields.emplace_hint(fields.end(),field.key(),field.value());}
     local["x"]=local["y"]=local["angle"]=0;local["attached"]=true;local_ready=true;
    }
    {ContactTimer timer(pass.cache.profile?&pass.cache.stats.narrow_ms:nullptr);for(auto* candidate:candidates){auto& part=*candidate;++fragment_stats.narrow_phase_pairs;
     SurfaceContact contact;double fraction;
     if(iteration==0&&dt>0&&swept_contact(*sim.catalog,part,ra,ba,ship.state,local,rb,old,state,fraction,contact)){
      if(!use_sweep||fraction<earliest-1e-9||std::abs(fraction-earliest)<=1e-9&&contact.depth>deepest){selected_ship=&ship;selected_part=&part;selected_before=ba;selected_contact=contact;selected_body=body_number;earliest=fraction;deepest=contact.depth;use_sweep=true;}
     }else if(!use_sweep&&find_contact(*sim.catalog,part,ra,ship.state,local,rb,state,contact)){
      auto relative=Vec2d{(state.vx-ship.state.vx)*1000,(state.vy-ship.state.vy)*1000}+perpendicular(contact.point-Vec2d{(state.x-ship.state.x)*1000,(state.y-ship.state.y)*1000})*state.omega-perpendicular(contact.point)*ship.state.omega;
      if(contact.depth>deepest&&(contact.depth>.00001||relative.dot(contact.normal)<-.000001)){selected_ship=&ship;selected_part=&part;selected_before=ba;selected_contact=contact;selected_body=body_number;deepest=contact.depth;}
     }
    }}
   }
   if(!selected_ship)break;
   const bool target_was_destroyed=benchmark_contacts&&flag(*selected_part,"destroyed");
   auto ra=rigid(*selected_ship);Response response;bool solved=solve_pair(sim,ra,*selected_part,rb,local,selected_before,old,use_sweep?dt:0,use_sweep,spatial_index?&selected_contact:nullptr,use_sweep?earliest:1,&response);
   // The response can translate the contacted hull as well as changing its
   // velocity. Refit before the next fragment or iterative contact query.
   if(body_index)body_index->refit(selected_body,body_envelope(bodies[selected_body]));if(!solved)break;
   if(benchmark_contacts&&response.normal>1e-9)record_fragment_benchmark_contact(sim,piece,*selected_ship,*selected_part,use_sweep,response.normal,response.energy,target_was_destroyed);
   if(finite_fragment){
    // Keep the first impact and energetic ricochets on the full CCD/impulse
    // path. A finite fragment stops participating after three actual impacts,
    // or after it settles; the debris owner fades its surviving artwork.
    if(response.normal>1e-9)piece["cppDebrisContactCount"]=number(piece,"cppDebrisContactCount")+1;
    const Vec2d lever=selected_contact.point-Vec2d{(state.x-selected_ship->state.x)*1000,(state.y-selected_ship->state.y)*1000};
    const auto relative=Vec2d{(state.vx-selected_ship->state.vx)*1000,(state.vy-selected_ship->state.vy)*1000}+perpendicular(lever)*state.omega-perpendicular(selected_contact.point)*selected_ship->state.omega;
    const double relative_spin=state.omega-selected_ship->state.omega;
    const double residual_energy=.5*rb.mass*relative.dot(relative)+.5*rb.inertia*relative_spin*relative_spin;
    if(number(piece,"cppDebrisContactCount")>=3||(relative.length()<2.5&&residual_energy<25.)){retire_fragment_collision(piece);break;}
   }
  }
  {ContactTimer timer(pass.cache.profile?&pass.cache.stats.state_write_ms:nullptr);piece["health"]=local_ready?local.value("health",piece.value("health",Json(100))):piece.value("health",Json(100));if(local_ready&&local.contains("cppLastCollisionS"))piece["cppLastCollisionS"]=local["cppLastCollisionS"];
  if(local_ready&&flag(local,"destroyed")){piece["destroyed"]=true;piece["health"]=0;}
  if(!spatial_index){auto stored=state_to_json(state);piece["s"]=stored;for(const auto& q:stored.items())piece[q.key()]=q.value();}
  else{static const std::array<std::string,7> keys={"omega","t","theta","vx","vy","x","y"};const double values[]={state.omega,state.t,state.theta,state.vx,state.vy,state.x,state.y};auto stored=piece.find("s");
   // The source state was validated before any response. Seven keys therefore
   // means precisely the canonical state object. Imported extra keys still
   // take the original complete replacement, so normalization is unchanged.
   if(stored!=piece.end()&&stored->is_object()&&stored->size()==keys.size()){size_t i=0;for(auto& value:stored->get_ref<Json::object_t&>())value.second=values[i++];}else piece["s"]=state_to_json(state);
   for(size_t i=0;i<keys.size();++i)piece[keys[i]]=values[i];
  }}
 }
 if(pass.cache.profile){ContactTimer timer(&pass.cache.stats.local_cleanup_ms);local=Json();}
 if(body_index){const auto counts=body_index->stats();pass.cache.stats.body_queries=counts.queries;pass.cache.stats.body_candidates=counts.body_candidates;pass.cache.stats.body_index_nodes=counts.node_tests;pass.cache.stats.body_refits=counts.refits;pass.cache.stats.body_fallbacks=counts.fallbacks;}
}
FragmentCollisionStats last_fragment_collision_stats(){return fragment_stats;}
ContactPassStats last_rigid_contact_pass_stats(){return rigid_pass_stats;}
ContactPassStats last_fragment_contact_pass_stats(){return fragment_pass_stats;}
Json fragment_geometry_cache_profile(){const auto& cache=fragment_geometry_memo;const auto& ordinary=ordinary_geometry_memo;return {{"entries",cache.entries.size()},{"bytes",cache.bytes},{"peakEntries",cache.peak_entries},{"peakBytes",cache.peak_bytes},{"hits",cache.hits},{"builds",cache.builds},{"evictions",cache.evictions},{"entryBudget",MAX_PHYSICAL_FRAGMENTS},{"byteBudget",32*1024*1024},{"ordinary",{{"entries",ordinary.entries.size()},{"bytes",ordinary.bytes},{"peakEntries",ordinary.peak_entries},{"peakBytes",ordinary.peak_bytes},{"hits",ordinary.hits},{"builds",ordinary.builds},{"evictions",ordinary.evictions},{"entryBudget",8192},{"byteBudget",16*1024*1024}}}};}
}
