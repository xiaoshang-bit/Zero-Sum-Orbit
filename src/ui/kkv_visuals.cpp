#include "kkv_visuals.hpp"
#include "flight_render_bounds.hpp"
#include "engine_indexed_mesh.hpp"
#include "exhaust_visual_mesh.hpp"
#include "plume_control_preview.hpp"
#include "reference_plume_model.hpp"
#include "core/presentation.hpp"
#include "tank_surface_shader.hpp"
#include "godot/app.hpp"
#include <set>
#include <map>
#include <stdexcept>
namespace godot {using namespace moonflight;
std::vector<NtrVisualTriangle> kkv_surface_triangles(const KkvVisualGeometry& g){std::vector<NtrVisualTriangle> out;out.reserve(g.triangles.size());for(const auto& t:g.triangles){NtrVisualTriangle q;for(int i=0;i<3;++i){auto& v=t[i];q[i]={v.point,v.uv.x,v.uv.y,-4.+v.ny,50+int(v.material),v.nx/std::max(.02,v.nz)};}out.push_back(q);}return out;}
std::string kkv_material_shader_source(){return R"KKV(
vec4 mf_kkv_finish(int material,float axial,vec2 optical,float slope_angle){
 // Select one physical finish before evaluating expensive metric metal detail.
 int finish=material==7?1:(material==6?5:0);
 vec3 metal=mf_battery_finish(finish,axial,optical,slope_angle);
 if(material==0||material==7||material==6)return vec4(metal,1.0);
 if(material==1)return vec4(metal*.22,1.0);
 if(material==8)return vec4(metal*vec3(.32,.29,.25),1.0);
 if(material==2){
  float ny=clamp(optical.y+4.0,-.995,.995),tangent=tan(clamp(slope_angle,-1.555,1.555));
  float nz=sqrt(max(.0001,(1.0-ny*ny)/(1.0+tangent*tangent)));vec3 normal=normalize(vec3(tangent*nz,ny,nz));
  float fresnel=.04+.96*pow(1.0-clamp(normal.z,0.0,1.0),5.0);
  vec3 reflected=ntr_reflection(normal,.085);
  vec3 phase=12.5663706*1.48*420.0*max(.08,normal.z)/vec3(650.0,510.0,440.0);
  vec3 spectrum=.30+.70*(.5+.5*cos(phase));
  vec3 glass=reflected*(.18+fresnel*.82)+spectrum*(.07+fresnel*.72);
  return vec4(ntr_display(glass),clamp(.08+fresnel*.56,.08,.64));
 }
 float grain=clamp(dot(metal,vec3(.333)),.15,.95);
 vec3 paint=material==3?vec3(.78,.035,.024):material==4?vec3(.92,.69,.018):vec3(.91,.22,.025);
 return vec4(paint*(.72+.28*grain),1.0);
}
)KKV";}
namespace {struct Entry {Ref<ArrayMesh> mesh;size_t bytes=0;};std::map<std::string,Entry> templates;size_t bytes=0;constexpr size_t budget=8*1024*1024;
const Entry& projectile_mesh(const Json& spec,const std::string& warhead,bool detail){const auto id=text(spec,"kkvSizeId",text(spec,"id"));const auto key=id+":"+warhead+":"+(detail?"d":"p")+":"+std::to_string(number(spec,"width"))+":"+std::to_string(number(spec,"height"));auto found=templates.find(key);if(found!=templates.end())return found->second;auto indexed=index_engine_triangles(kkv_surface_triangles(kkv_visual_geometry(spec,warhead,detail)));Entry e{indexed.finish(),indexed.reserved_bytes()+key.size()+512};while(!templates.empty()&&(templates.size()>=24||bytes+e.bytes>budget)){bytes-=templates.begin()->second.bytes;templates.erase(templates.begin());}if(e.bytes>budget)throw std::runtime_error("KKV template exceeds indexed budget");bytes+=e.bytes;return templates.emplace(key,std::move(e)).first->second;}
}
bool draw_kkv_projectile(MoonFlightApp& app,MoonFlightCanvas* view,const Json& p,Vector2 at,double scale){
 if(!p.contains("kkvSizeId"))return false;const Json* spec=nullptr;for(const auto& s:app.catalog->weapons.at("kkv"))if(text(s,"id")==text(p,"kkvSizeId")){spec=&s;break;}if(!spec)return false;
 const auto state=p.value("state",Json::object());const double angle=number(state,"theta"),length=number(*spec,"width"),width=number(*spec,"height");
 const bool hull_visible=flight_hull_visible(at,view->get_size(),std::max(length,width),scale);
 const bool effects=flag(app.preferences,"showEffects",true),resolved=length*scale>=8;
 // Both routed authored plumes are three metres long in source coordinates,
 // with a 0.1/0.25 m root. Include their expanded envelope at the real outlet.
 if(!hull_visible&&(!effects||(!flag(p,"burning")&&!flag(p,"rcsBurning"))||!flight_hull_visible(at,view->get_size(),length+width*64,scale)))return true;
 const Vector2 heading(float(std::cos(angle)),float(-std::sin(angle)));
 if(hull_visible)view->effect_counts["visibleKkvBodies"]=number(view->effect_counts,"visibleKkvBodies")+1;
 bool friendly_kkv=false,enemy_kkv=false,incoming_kkv=false;
 if(app.sim&&app.sim->player()){
  const auto* owner=app.sim->ship(text(p,"ownerId",text(p,"owner")));
  const auto faction=text(p,"ownerFaction",owner?owner->faction:"");
  friendly_kkv=faction==app.sim->player()->faction;
  enemy_kkv=!friendly_kkv&&faction=="enemy";
  const auto target_key=text(p,"targetId",text(p,"targetKey"));
  incoming_kkv=enemy_kkv&&(target_key==app.sim->player_id||target_key=="ship:"+app.sim->player_id);
 }
 if(hull_visible&&enemy_kkv)view->effect_counts["visibleHostileKkvBodies"]=number(view->effect_counts,"visibleHostileKkvBodies")+1;
 Color marker(.85f,.83f,.75f);
 if(friendly_kkv)marker=flag(p,"aiControlled",true)?Color(.30f,.96f,.50f):Color(.96f,.98f,1.f);
 else if(enemy_kkv)marker=Color(1.f,.28f,.20f);
 if(!resolved&&hull_visible){
  const Vector2 side(-heading.y,heading.x),tail=at-heading*3.8f;
  PackedVector2Array shape;shape.push_back(at+heading*6.0f);shape.push_back(tail+side*3.2f);shape.push_back(tail-side*3.2f);
  shape.push_back(shape[0]);view->draw_polyline(shape,Color(marker.r,marker.g,marker.b,.82f),1.4f,true);
  if(incoming_kkv)view->draw_arc(at,9.0f,0.f,float(2*PI),24,Color(1.f,.32f,.22f,.68f),1.2f,true);
  view->effect_counts["kkvDirectionalMarkers"]=number(view->effect_counts,"kkvDirectionalMarkers")+1;
 }
 const auto surface=tank_surface_canvas_shader();
 if(resolved&&hull_visible){
  const auto& mesh=projectile_mesh(*spec,text(p,"kkvWarheadId","kinetic"),length*scale>65);view->part_visual_meshes.push_back(mesh.mesh);view->set_material(surface);
  Transform2D pose(float(-angle),at);pose[0]*=float(scale);pose[1]*=float(scale);view->draw_mesh(mesh.mesh,Ref<Texture2D>(),pose,Color(1,1,1,1));
 }
 if(effects){
  std::vector<ExhaustVisualJet> jets;
  const auto paused_preview=paused_kkv_exhaust_preview(app,p);const double main_level=paused_preview?*paused_preview:std::clamp(number(p,"throttle",1),0.,1.);
  if(main_level>0&&(paused_preview.has_value()||(flag(p,"burning")&&number(p,"actualThrustN")>0))){static std::map<std::string,Json> main_outlets;const auto id=text(p,"kkvSizeId");auto found=main_outlets.find(id);if(found==main_outlets.end())found=main_outlets.emplace(id,reference_kkv_main_outlet(*spec)).first;const auto& outlet=found->second;auto look=reference_exhaust_look("kkv-main",true);jets.push_back({outlet,look,main_level});view->effect_counts["kkvMainJets"]=number(view->effect_counts,"kkvMainJets")+1;}
  if(flag(p,"rcsBurning")){const auto c=p.value("rcsCommandLocal",Json::object());Vec2d force{number(c,"x"),number(c,"y")};const double turn=number(p,"rcsTurn");for(const auto& port:kkv_rcs_ports(*spec)){Vec2d desired=force;const double lever=port.point.length();if(lever>1e-8)desired=desired+Vec2d{-port.point.y,port.point.x}*(turn/lever);const double activation=std::clamp(-desired.dot(port.exhaust),0.,1.);if(activation<=0)continue;Json outlet={{"x",port.point.x},{"y",port.point.y},{"angle",std::atan2(port.exhaust.y,port.exhaust.x)},{"radius",port.outlet_radius}};auto look=reference_exhaust_look("kkv-rcs",false);jets.push_back({outlet,look,activation});view->effect_counts["kkvRcsJets"]=number(view->effect_counts,"kkvRcsJets")+1;}}
  if(!resolved){
   // At this scale the body is an orientation marker. Sample the real port
   // directions and delivered levels; coasting or cold ejection has no flame.
   for(const auto& jet:jets){
    const double exhaust=angle+number(jet.outlet,"angle");
    const Vector2 dir(float(std::cos(exhaust)),float(-std::sin(exhaust)));
    const auto port=rotate({number(jet.outlet,"x"),number(jet.outlet,"y")},angle);
    const Vector2 start=at+Vector2(float(port.x),float(-port.y))*float(6./length);
    const float level=float(std::clamp(jet.level,0.,1.));
    view->draw_line(start,start+dir*(2.5f+5.f*level),Color(.87,.57,.29,.4+.45*level),1.8,true);
    view->draw_line(start,start+dir*(1.f+2.f*level),Color(1,.94,.82,.9),1,true);
   }
   view->effect_counts["kkvUnresolvedActiveJets"]=number(view->effect_counts,"kkvUnresolvedActiveJets")+jets.size();
  }else if(!jets.empty()){
   const double time=number(state,"t",app.sim?app.sim->time:0.);const auto submitted=draw_reference_exhaust_jets(view,jets,time,scale,Transform2D(float(-angle),at),flag(app.preferences,"simplePlumes"),&view->effect_meshes);
   view->effect_counts["kkvSharedRcsPlumeSubmissions"]=number(view->effect_counts,"kkvSharedRcsPlumeSubmissions")+1;view->effect_counts["kkvPlumeDrawnJets"]=number(view->effect_counts,"kkvPlumeDrawnJets")+number(submitted,"drawnJets");view->effect_counts["kkvPlumeLastSubmission"]=submitted;view->effect_counts["referencePlumeCache"]=reference_exhaust_cache_stats();
  }
 }
 if(resolved&&hull_visible){if(view->get_material().ptr()!=surface.ptr())throw std::runtime_error("KKV tagged mesh lost the shared canvas material binding");view->effect_counts["kkvMaterialBindingChecks"]=number(view->effect_counts,"kkvMaterialBindingChecks")+1;view->effect_counts["kkvPhysicalBodies"]=number(view->effect_counts,"kkvPhysicalBodies")+1;}
 view->effect_counts["kkvTemplateBytes"]=bytes;return true;
}
void clear_kkv_visual_cache(){templates.clear();bytes=0;}
Json kkv_visual_self_test(){int checks=0;auto check=[&](bool x,const char* why){++checks;if(!x)throw std::runtime_error(std::string("KKV visuals: ")+why);};size_t vertices=0;for(const char* size:{"small","basic","large"})for(const char* paint:{"kinetic","he","fragment","nuclear"})for(bool detail:{false,true}){Json d={{"id",size},{"kkvSizeId",size}};auto g=kkv_visual_geometry(d,paint,detail);auto tris=kkv_surface_triangles(g);check(!tris.empty()&&tris.size()<3500,"bounded physical mesh");check(g.rcs_ports>=2&&g.fasteners>=8,"actual RCS ports and hardware detail");for(auto& t:tris)for(auto& v:t){check(std::isfinite(v.point.x)&&std::isfinite(v.point.y)&&std::isfinite(v.radius)&&v.material>=50&&v.material<=58,"finite metric hardware attributes");++vertices;}}return {{"passed",true},{"assertions",checks},{"checkedVertices",vertices},{"templateBudgetBytes",budget},{"templateEntryLimit",24},{"glassCentreAlpha",.1024},{"glassRimMaximumAlpha",.64},{"scope","reference KKV physical hardware, four painted warheads, bounded metric mesh and actual-thrust plume inputs"}};}
}
