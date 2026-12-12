#include "godot/app.hpp"
#include "core/celestial_system.hpp"
#include "core/celestial.hpp"
#include "celestial_map_model.hpp"
#include "navigation_display.hpp"
#include "compact_numbers.hpp"
#include "planetary_ring_model.hpp"
#include "planetary_ring_shader.hpp"
#include "planetary_ring_palette.hpp"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include "flight_hud_shared.hpp"
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <algorithm>
#include <set>
using namespace moonflight;
namespace godot {
namespace {
String text_ui(const std::string& value){return String::utf8(value.c_str());}
std::string raw(const String& value){return value.utf8().get_data();}
String measure(double value,const char* unit,int digits=2){return text_ui(compact_unit_value(value,unit,digits));}
std::string selected(MoonFlightApp* app){return raw(app->get_meta("selected_celestial_body",String()));}
celestial_map::Projection projection(MoonFlightApp* app,MoonFlightCanvas* view){auto size=view->get_size();return {app->map_reference()+app->camera,size.x,size.y,app->span_km};}
Vector2 point(Vec2d value){return {float(value.x),float(value.y)};}
Vec2d position(const std::string& id,double time){auto b=body(id,time);return {b.x,b.y};}
double child_extent(const std::string& id){double extent=0;for(const auto& child:celestial_children(id)){const auto& d=require_celestial_body(child);extent=std::max(extent,d.orbit_radius_km*(1+d.eccentricity)+d.radius_km);}return extent;}
double body_visual_cull_radius(const CelestialBody& d,double radius){
    if(planetary_rings::supported(d.id))return radius*planetary_rings::outer_radius(d.id)/std::max(1.,d.radius_km)*1.02;
    if(!d.ring_texture_id.empty()){
        constexpr double kSaturnARingOuterKm=136775.0;
        const double ratio=d.id=="saturn"?(kSaturnARingOuterKm/std::max(1.0,d.radius_km)):2.35;
        return std::max(radius*1.15,radius*ratio/0.940*1.08);
    }
    return radius*1.15;
}
// Expand the focused hierarchy first, then include any catalog body that is
// actually inside the current camera. This keeps the overview cheap while
// allowing a sibling such as Mercury to remain selectable when the user pans
// away from an Earth frame and zooms in on it.
std::vector<std::string> visible_hierarchy(MoonFlightApp* app,MoonFlightCanvas* view){
    const auto camera=projection(app,view);std::string anchor=app->map_frame_body();
    if(!celestial_known(anchor))anchor=celestial_root_id();
    const auto chosen=selected(app);const double scale=camera.scale();
    // Do not switch the render anchor at SOI thresholds. That caused orbit
    // paths to jump outward while the user was only changing zoom.
    std::vector<std::string> result,pending{anchor};std::set<std::string> included;
    while(!pending.empty()){
        auto id=std::move(pending.back());pending.pop_back();if(!included.insert(id).second)continue;
        result.push_back(id);const auto at=camera.project(position(id,app->sim->time));
        const auto& d=require_celestial_body(id);
        const bool expand=id==anchor||id==chosen||(camera.visible(at,body_visual_cull_radius(d,d.radius_km*scale),96)&&child_extent(id)*scale>=14.);
        if(expand){const auto children=celestial_children(id);for(auto it=children.rbegin();it!=children.rend();++it)pending.push_back(*it);}
    }
    for(const auto& candidate:celestial_map_bodies()){
        if(included.find(candidate)!=included.end())continue;
        const auto& d=require_celestial_body(candidate);
        const auto at=camera.project(position(candidate,app->sim->time));
        const double radius=celestial_map::planet_draw_radius(d.radius_km*scale,camera.width,camera.height,candidate==chosen||candidate==app->map_frame_body());
        if(camera.visible(at,body_visual_cull_radius(d,radius),96)||candidate==chosen) {included.insert(candidate);result.push_back(candidate);}
    }
    if(!chosen.empty()&&celestial_known(chosen)&&included.insert(chosen).second)result.push_back(chosen);
    return result;
}
void path(MoonFlightCanvas* view,const celestial_map::Projection& camera,const std::vector<Vec2d>& local,Vec2d origin,Color ink,float width,bool dashed=false){
    PackedVector2Array line;
    auto flush=[&](){if(line.size()>1)view->draw_polyline(line,ink,width,true);line=PackedVector2Array();};
    for(size_t i=1;i<local.size();++i){auto a=camera.project(origin+local[i-1]),b=camera.project(origin+local[i]);
        if(!celestial_map::clip_segment(a,b,camera.width,camera.height)||(dashed&&(i/4)%2)){flush();continue;}
        if(line.is_empty())line.push_back(point(a));line.push_back(point(b));
    }flush();
}
void circle(MoonFlightCanvas* view,const celestial_map::Projection& camera,Vec2d center,double radius,Color ink,float width,bool dashed=false){
    if(!(radius>0)||!std::isfinite(radius))return;
    const auto offset=center-camera.center;const double pixels=radius*camera.scale(),diagonal=std::hypot(camera.width,camera.height);
    double middle=0,half=PI;
    if(pixels>diagonal*4){if(std::abs(offset.length()-radius)*camera.scale()>diagonal)return;middle=std::atan2(-offset.y,-offset.x);half=std::min(PI,diagonal/pixels);}
    constexpr int steps=192;std::vector<Vec2d> line;line.reserve(steps+1);
    for(int i=0;i<=steps;++i){const double a=middle-half+2*half*i/steps;line.push_back({radius*std::cos(a),radius*std::sin(a)});}
    path(view,camera,line,center,ink,width,dashed);
}
}
void clear_celestial_hover(MoonFlightApp* app){if(!app)return;app->celestial_pointer_valid=false;if(app->canvas)app->canvas->queue_redraw();}
double MoonFlightApp::celestial_map_span(const std::string& id)const{
    const auto& d=require_celestial_body(id);
    // A body focus is a close inspection view.  Framing a planet together
    // with its moon orbit makes the planet only a few pixels wide (Earth was
    // effectively invisible); child orbits remain available after zooming
    // out.  The root system keeps the full hierarchy framing below.
    if(id!=celestial_root_id())return std::max(20.,d.radius_km*16.);
    return celestial_map::framed_span(d.radius_km,child_extent(id));
}
double MoonFlightApp::celestial_map_min_span()const{return 1e-6;}
double MoonFlightApp::celestial_map_limit()const{
    const double root=celestial_map_span(celestial_root_id());return std::max(1000.,root*2.);
}
void MoonFlightApp::build_celestial_map_controls(Control* parent,Vector2 at,Vector2 size){
    auto* row=memnew(HBoxContainer);parent->add_child(row);place(row,at,size);row->add_theme_constant_override("separation",5);
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"全星系","celestial:root"},{"太阳","celestial:close:sun"},{"当前系","celestial:current"},{"飞船","celestial:ship"}})flight_ui::action(this,row,text_ui(item.first),text_ui(item.second),{52,26},10);
    auto* picker=memnew(OptionButton);row->add_child(picker);picker->set_name("CelestialFocusPicker");picker->set_custom_minimum_size({108,26});picker->set_fit_to_longest_item(false);picker->set_h_size_flags(Control::SIZE_SHRINK_BEGIN);flight_ui::button_style(picker,10,5);
    Json ids=Json::array();int chosen=0;const auto focus=map_frame_body();
    auto focus_ids=celestial_map_bodies();const auto root=celestial_root_id();
    if(std::find(focus_ids.begin(),focus_ids.end(),root)==focus_ids.end())focus_ids.insert(focus_ids.begin(),root);
    for(const auto& id:focus_ids){const auto& d=require_celestial_body(id);String title=id==root?tr_text("全星系"):tr_text(d.name);if(title.length()>10)title=title.substr(0,9)+text_ui("…");picker->add_item(title);picker->set_item_tooltip(int(ids.size()),text_ui(d.id));picker->set_item_metadata(int(ids.size()),text_ui(d.id));if(id==focus)chosen=int(ids.size());ids.push_back(id);}
    if(!ids.empty())picker->select(chosen);picker->connect("item_selected",callable_mp(this,&MoonFlightApp::celestial_map_choose));set_meta("celestial_focus_ids",text_ui(ids.dump()));set_meta("celestial_controls_revision",int64_t(celestial_catalog_revision()));
}
void MoonFlightApp::celestial_map_choose(int index){
    const auto ids=Json::parse(raw(get_meta("celestial_focus_ids",String("[]"))));if(index<0||size_t(index)>=ids.size())return;
    celestial_map_action("celestial:focus:"+ids[size_t(index)].get<std::string>());
}
bool MoonFlightApp::celestial_map_action(const std::string& command){
    if(command.rfind("celestial:",0)!=0)return false;if(!sim||!sim->player())return true;
    std::string id;
    if(command=="celestial:test:earth-mars-floor"){const auto earth=body("earth",sim->time),mars=body("mars",sim->time);map_view=true;map_focus="earth";camera={mars.x-earth.x,mars.y-earth.y};span_km=celestial_map_min_span();set_meta("selected_celestial_body",text_ui("mars"));sync_scene();rebuild();return true;}
    if(command=="celestial:ship"){map_view=true;map_focus="ship";camera={};span_km=std::max(300.,number(sim->player()->stats,"radius")*.008);sync_scene();rebuild();return true;}
    if(command=="celestial:shadow:earth-moon"||command.rfind("celestial:eclipse:",0)==0){
        // Development verification: find the anti-sunward (full-Moon) epoch,
        // then optionally offset it by seconds to inspect ingress/totality/egress.
        double offset=0.;
        if(command.rfind("celestial:eclipse:",0)==0)offset=std::stod(command.substr(18));
        double best_t=sim->time,best_alignment=-2.;
        for(double t=0.;t<40.*86400.;t+=300.){
            const auto earth=body("earth",t),moon=body("moon",t);const Vec2d anti{earth.x,earth.y};const double sun_length=std::hypot(anti.x,anti.y);
            const Vec2d relative{moon.x-earth.x,moon.y-earth.y};const double moon_length=std::hypot(relative.x,relative.y);
            if(!(sun_length>1e-9&&moon_length>1e-9))continue;
            const double alignment=(relative.x*anti.x+relative.y*anti.y)/(moon_length*sun_length);
            if(alignment>best_alignment){best_alignment=alignment;best_t=t;}
        }
        sim->time=best_t+offset;map_view=true;map_focus="body:moon";camera={};span_km=6000.;set_meta("selected_celestial_body",text_ui("moon"));set_meta("eclipse_sequence",true);sync_scene();rebuild();return true;
    }
    if(command.rfind("celestial:anim:",0)==0){set_meta("celestial_anim_time",std::stod(command.substr(15)));if(canvas)canvas->queue_redraw();return true;}
    if(command=="celestial:deselect"){set_meta("selected_celestial_body",String());if(canvas)canvas->queue_redraw();return true;}
    if(command.rfind("celestial:offset:",0)==0){
        // Verification helper: celestial:offset:<id>:<dx_km>:<dy_km>:<span_km>
        const std::string rest=command.substr(17);
        const size_t p1=rest.find(':'),p2=p1==std::string::npos?std::string::npos:rest.find(':',p1+1),p3=p2==std::string::npos?std::string::npos:rest.find(':',p2+1);
        if(p1!=std::string::npos&&p2!=std::string::npos&&p3!=std::string::npos){
            id=rest.substr(0,p1);
            if(celestial_known(id)){
                const double dx=std::stod(rest.substr(p1+1,p2-p1-1));
                const double dy=std::stod(rest.substr(p2+1,p3-p2-1));
                const double sp=std::stod(rest.substr(p3+1));
                map_view=true;map_focus="body:"+id;camera={dx,dy};
                span_km=std::clamp(sp,celestial_map_min_span(),celestial_map_limit());
                sync_scene();rebuild();
            }
        }
        return true;
    }
    if(command.rfind("celestial:close:",0)==0){id=command.substr(16);if(!celestial_known(id))return true;const auto& def=require_celestial_body(id);map_view=true;map_focus="body:"+id;camera={};span_km=std::max(20.,def.radius_km*(def.ring_texture_id.empty()?5.:6.8));set_meta("selected_celestial_body",text_ui(id));sync_scene();rebuild();return true;}
    if(command.rfind("celestial:floor:",0)==0){id=command.substr(16);if(!celestial_known(id))return true;map_view=true;map_focus="body:"+id;camera={};span_km=celestial_map_min_span();set_meta("selected_celestial_body",text_ui(id));sync_scene();rebuild();return true;}
    if(command=="celestial:root")id=celestial_root_id();
    else if(command=="celestial:current")id=celestial_known(sim->player()->frame)?sim->player()->frame:celestial_root_id();
    else if(command.rfind("celestial:focus:",0)==0)id=command.substr(16);
    else return true;
    if(!celestial_known(id))return true;map_view=true;map_focus="body:"+id;camera={};span_km=celestial_map_span(id);set_meta("selected_celestial_body",text_ui(id));flight_zoom_motion.cancel();sync_scene();rebuild();return true;
}
bool MoonFlightApp::celestial_map_click(MoonFlightCanvas* view,Vector2 pointer,bool focus){
    if(!map_view||!sim||!sim->player())return false;const auto camera_view=projection(this,view);double best=INFINITY;std::string hit;
    for(const auto& id:visible_hierarchy(this,view)){const auto& d=require_celestial_body(id);const auto at=camera_view.project(position(id,sim->time));const bool focused=id==selected(this)||id==map_frame_body();const double radius=celestial_map::planet_draw_radius(d.radius_km*camera_view.scale(),camera_view.width,camera_view.height,focused),distance=(Vec2d{pointer.x,pointer.y}-at).length();
        const double edge=std::max(0.,distance-radius);if(edge<=10.&&(edge<best||hit.empty())){best=edge;hit=id;}}
    if(hit.empty()){set_meta("selected_celestial_body",String());view->queue_redraw();return false;}
    set_meta("selected_celestial_body",text_ui(hit));set_meta("celestial_selected_revision",int64_t(celestial_catalog_revision()));
    // A celestial hit consumes the same gesture. Do not let an earlier blank
    // orbit-site probe create a maneuver or collapse the selection on release.
    set_meta("navigation_has_pending",false);set_meta("navigation_dragging",false);
    if(focus)celestial_map_action("celestial:focus:"+hit);else view->queue_redraw();return true;
}
namespace {
Ref<Shader> shared_planet_shader;
Ref<Shader> shared_atmosphere_shader;
Ref<Shader> shared_night_shader;
Ref<Shader> shared_cloud_shader;
Ref<Shader> shared_sun_shader;
Ref<Shader> shared_sun_glow_shader;
Ref<Shader> shared_sun_flare_shader;
Ref<Shader> shared_ring_shader;
Ref<Shader> shared_procedural_ring_shader;
Ref<Shader> shared_shadow_cone_shader;
Ref<Shader> planet_shader(){
    Ref<Shader>& shader=shared_planet_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform float planet_spin=0.0;
uniform float anim_time=0.0;
uniform int dynamic_mode=0;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
uniform vec2 sun_direction=vec2(1.0,0.0);
uniform vec4 base_tint=vec4(0.5,0.5,0.5,1.0);
uniform float has_texture=0.0;
uniform sampler2D surface_texture;
uniform sampler2D night_texture;
uniform sampler2D cloud_texture;
uniform float has_night=0.0;
uniform float has_clouds=0.0;
uniform float self_illuminated=0.0;
uniform float procedural_detail=1.0;
float hash21(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float vnoise(vec2 p){
    vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(hash21(i),hash21(i+vec2(1.0,0.0)),f.x),mix(hash21(i+vec2(0.0,1.0)),hash21(i+vec2(1.0,1.0)),f.x),f.y);
}
float fbm3(vec2 p){
    float v=0.0,a=0.5;
    mat2 rot=mat2(vec2(0.8,-0.6),vec2(0.6,0.8));
    for(int i=0;i<3;i++){v+=a*vnoise(p);p=rot*p*2.03+vec2(17.1,31.7);a*=0.5;}
    return v;
}
vec2 rot2(vec2 v,float a){float c=cos(a),s=sin(a);return vec2(v.x*c-v.y*s,v.x*s+v.y*c);}
// Shadow inputs.  The receiver and every occluder are given in kilometres in a
// frame whose origin is the star, so the offsets stay exact in single precision
// even for bodies billions of kilometres out.
uniform vec2 body_center_km=vec2(0.0);
uniform float body_radius_km=1.0;
uniform float star_radius_km=696340.0;
uniform float occluder_count=0.0;
uniform vec2 occluder_center_slot_0=vec2(0.0);
uniform float occluder_radius_slot_0=0.0;
uniform vec2 occluder_center_slot_1=vec2(0.0);
uniform float occluder_radius_slot_1=0.0;
uniform vec2 occluder_center_slot_2=vec2(0.0);
uniform float occluder_radius_slot_2=0.0;
uniform vec2 occluder_center_slot_3=vec2(0.0);
uniform float occluder_radius_slot_3=0.0;
uniform vec2 occluder_center_slot_4=vec2(0.0);
uniform float occluder_radius_slot_4=0.0;
#define OCCLUDER_COUNT 5
// Angular test between the star's disc and one occluding body's disc, as seen
// from a surface sample.  The star's angular radius sets the penumbra width and
// the occluder's sets the umbra width; both shrink with distance, which is why a
// distant moon produces only a partial eclipse and a very distant one none.
// `depth` is how far the sample sits below the silhouette plane, which is what
// makes the umbra edge bow around the receiver's limb instead of cutting a
// straight chord across it.
float occluded_fraction(vec3 surface_point,float depth){
    float visibility=1.0;
    // The slots are read through constant indices only.  Godot tracks each
    // uniform's own name, so indexing a local array built from them is not
    // guaranteed to survive every driver; unrolling keeps this portable.
    for(int i=0;i<OCCLUDER_COUNT;i++){
        float occluder_radius=occluder_radius_slot_0;
        vec2 occluder_center=occluder_center_slot_0;
        if(i==1){occluder_radius=occluder_radius_slot_1;occluder_center=occluder_center_slot_1;}
        else if(i==2){occluder_radius=occluder_radius_slot_2;occluder_center=occluder_center_slot_2;}
        else if(i==3){occluder_radius=occluder_radius_slot_3;occluder_center=occluder_center_slot_3;}
        else if(i==4){occluder_radius=occluder_radius_slot_4;occluder_center=occluder_center_slot_4;}
        if(occluder_radius<=0.0)continue;
        vec2 offset=occluder_center-surface_point.xy;
        // The star is the origin of this frame.
        vec2 to_star=-surface_point.xy;
        float star_distance=length(to_star);
        float occluder_distance=length(offset);
        if(star_distance<=1e-6||occluder_distance<=1e-6)continue;
        vec2 light_dir=to_star/star_distance;
        float along=dot(offset,light_dir);
        if(along<=0.0||along>=star_distance)continue;
        float sin_star=clamp(star_radius_km/star_distance,0.0,1.0);
        float sin_occluder=clamp(occluder_radius/occluder_distance,0.0,1.0);
        // Angular separation between the star's centre and the occluder's centre
        // as seen from this sample.  The occlusion depends on this angle, not on
        // the occluder's lateral offset alone: a nearby occluder that happens to
        // sit off-axis still covers the star when its own angular radius is large
        // enough to reach across.
        float separation=acos(clamp(dot(offset,to_star)/(occluder_distance*star_distance),-1.0,1.0));
        // The body's own curvature shifts the effective separation by the depth
        // term, which is what makes the umbra edge bow around the limb.
        float angle=separation+atan(depth/max(along,1e-4));
        float outer=asin(sin_occluder)+asin(sin_star);
        float inner=max(asin(sin_occluder)-asin(sin_star),0.0);
        float disk=1.0-smoothstep(inner,outer,angle);
        float coverage=clamp(sin_occluder/max(sin_star,1e-6),0.0,1.0);
        visibility=min(visibility,1.0-disk*coverage);
    }
    return clamp(visibility,0.0,1.0);
}
void fragment(){
    vec2 uv=uv_offset+UV*uv_scale;
    vec2 q=uv*2.0-1.0;float r2=dot(q,q);if(r2>1.0)discard;
    // Authored planet plates fill 10/11 (0.9090909) of the square quad, leaving a
    // transparent margin. Project spherical normals and eclipse geometry onto
    // that exact physical limb so surface curvature and shadow edges match 1:1.
    vec2 q_surf=q/0.9090909;
    float r_surf=length(q_surf);
    if(has_texture<0.5&&r_surf>1.0)discard;
    float r2_surf=min(r_surf*r_surf,1.0);
    float z=sqrt(max(0.0,1.0-r2_surf));
    vec2 q_clamp=r_surf>1.0?q_surf/r_surf:q_surf;
    vec3 n=normalize(vec3(q_clamp.x,-q_clamp.y,z));
    vec2 o=uv-vec2(0.5);
    float r_disc=length(o);
    float r_norm=clamp(r_disc/0.454545,0.0,1.0);
    // Keep any radial warp strictly zero at the pole and at the 0.909 circular limb.
    float limb_safe=smoothstep(0.05,0.22,r_norm)*smoothstep(0.995,0.86,r_norm);
    vec2 u_base=rot2(o,planet_spin)+vec2(0.5);
    vec2 u=u_base;
    float atmos_wisp=0.0;
    vec3 atmos_tint=vec3(1.0);
    if(dynamic_mode==2){
        // Jupiter: rigid drift with bounded alternating zonal waves and eddies.
        float jet=sin(r_norm*22.0)*0.72+0.35*sin(r_norm*41.0+1.2);
        float band_shift=anim_time*0.006+0.018*sin(anim_time*0.021)*jet*smoothstep(0.04,0.16,r_norm);
        vec2 o_band=rot2(o,planet_spin+band_shift);
        float ang=atan(o_band.y,o_band.x);
        float kh1=fbm3(vec2(o_band.x*16.0+anim_time*0.036,o_band.y*16.0-anim_time*0.028))-0.5;
        float kh2=fbm3(vec2(o_band.x*24.0-anim_time*0.044,o_band.y*24.0+anim_time*0.038))-0.5;
        vec2 swirl=rot2(vec2(kh1,kh2),ang)*0.0085*limb_safe;
        u=o_band+swirl+vec2(0.5);
        float streak=fbm3(vec2(o_band.x*22.0+band_shift*2.5,o_band.y*22.0));
        atmos_wisp=smoothstep(0.54,0.82,streak)*0.11*limb_safe;
        atmos_tint=mix(vec3(0.95,0.86,0.72),vec3(0.84,0.58,0.38),smoothstep(0.35,0.75,0.5+0.5*sin(r_norm*22.0)));
    }else if(dynamic_mode==3){
        // Saturn: silky differential zonal wind bands + subtle north polar hexagonal jet wave.
        float jet=sin(r_norm*16.0)*0.55+0.25*cos(r_norm*29.0);
        float hex_mask=exp(-pow((r_norm-0.20)/0.085,2.0));
        float ang0=atan(o.y,o.x);
        float hex_wave=0.016*cos(ang0*6.0-anim_time*0.055)*hex_mask;
        float band_shift=anim_time*0.004+0.014*sin(anim_time*0.018)*jet*smoothstep(0.04,0.16,r_norm)+hex_wave;
        vec2 o_band=rot2(o,planet_spin+band_shift);
        float w=fbm3(vec2(o_band.x*15.0+anim_time*0.024,o_band.y*15.0-anim_time*0.018))-0.5;
        u=o_band+vec2(w,-w)*0.0045*limb_safe+vec2(0.5);
        float haze=fbm3(vec2(o_band.x*18.0-anim_time*0.028,o_band.y*18.0+anim_time*0.020));
        atmos_wisp=smoothstep(0.56,0.84,haze)*0.08*limb_safe+hex_mask*0.045*(0.5+0.5*cos(ang0*6.0-anim_time*0.055));
        atmos_tint=vec3(0.97,0.90,0.74);
    }else if(dynamic_mode==4){
        // Venus: 4-day super-rotating retrograde sulfuric acid cloud deck + chevron waves.
        float super_rot=-anim_time*0.0087+0.018*sin(anim_time*0.016)*(0.62+0.48*r_norm);
        vec2 o_v=rot2(o,planet_spin+super_rot);
        float wave1=fbm3(o_v*11.0+vec2(anim_time*0.024,-anim_time*0.015))-0.5;
        float wave2=fbm3(o_v*19.0-vec2(anim_time*0.032,anim_time*0.022))-0.5;
        u=o_v+vec2(wave1,wave2)*0.011*limb_safe+vec2(0.5);
        atmos_wisp=smoothstep(0.46,0.80,0.5+wave1+0.45*wave2)*0.12*limb_safe;
        atmos_tint=vec3(1.0,0.91,0.72);
    }else if(dynamic_mode==5){
        // Uranus & Neptune: high-speed methane jet bands + drifting bright methane-ice cirrus.
        float jet=0.55+0.45*sin(r_norm*14.0+0.6);
        vec2 o_ice=rot2(o,planet_spin+anim_time*0.0066+0.018*sin(anim_time*0.020)*(jet-0.55));
        float w=fbm3(o_ice*14.0+vec2(anim_time*0.032,-anim_time*0.018))-0.5;
        u=o_ice+vec2(w,-w*0.6)*0.006*limb_safe+vec2(0.5);
        vec2 o_cirrus=rot2(o,planet_spin+anim_time*0.010+0.018*sin(anim_time*0.017)*(0.7+0.3*r_norm));
        float cirrus=fbm3(o_cirrus*22.0+vec2(0.0,anim_time*0.018));
        atmos_wisp=smoothstep(0.66,0.86,cirrus)*0.15*limb_safe;
        atmos_tint=vec3(0.84,0.95,1.0);
    }else if(dynamic_mode==6){
        // Mars & Titan: gentle high-altitude dust/ice wisps without obscuring surface features.
        vec2 o_w=rot2(o,planet_spin+anim_time*0.0035+0.012*sin(anim_time*0.014)*(0.5+0.5*r_norm));
        float wisp=fbm3(o_w*13.0+vec2(anim_time*0.018,-anim_time*0.014));
        atmos_wisp=smoothstep(0.62,0.86,wisp)*0.08*limb_safe;
        atmos_tint=mix(base_tint.rgb,vec3(0.98,0.88,0.76),0.65);
    }
    // CanvasItem polygons bind their authored image to the built-in TEXTURE
    // sampler. Use it directly so profile textures survive every renderer.
    vec4 tex=has_texture>0.5?texture(TEXTURE,u):base_tint;
    // This is a 2-D system view.  Project the physical Sun-to-body vector on
    // the screen; inventing a camera-depth component here creates a false
    // circular terminator.  The sphere normal still supplies the curved
    // silhouette and surface falloff.
    vec2 sun2=normalize(sun_direction);
    float ndot=dot(n,normalize(vec3(sun2.x,-sun2.y,0.0)));
    float light=smoothstep(-0.025,0.10,ndot);
    float reflected=self_illuminated>0.5?1.0:(0.006+0.994*light);
    float micro=fbm3(u*32.0)-0.5;
    vec3 color=tex.rgb*reflected*(0.985+0.03*procedural_detail*micro);
    if(atmos_wisp>0.001){
        color=mix(color,atmos_tint*(0.05+0.95*light),atmos_wisp*(0.15+0.85*light));
    }
    float cloud_cover=0.0;
    vec3 earth_cloud_rgb=vec3(0.95,0.97,1.0);
    float earth_cloud_alpha=0.0;
    if(has_clouds>0.5){
        if(dynamic_mode==1){
            // Rigid cloud drift plus bounded weather waves. Differential
            // time*radius rotation winds the texture into ever finer spirals.
            float weather_wave=0.020*sin(anim_time*0.013)*sin(r_norm*5.2-1.05);
            float drift1=planet_spin+anim_time*0.0045+weather_wave;
            vec2 o_c1=rot2(o,drift1);
            vec2 weather_phase=vec2(sin(anim_time*0.024),cos(anim_time*0.017)-1.0);
            float e1=fbm3(o_c1*12.0+weather_phase*0.85)-0.5;
            float e2=fbm3(o_c1*20.0+vec2(sin(anim_time*0.032),cos(anim_time*0.022)-1.0)*0.65)-0.5;
            vec2 swirl=vec2(e1,e2)*0.009*limb_safe;
            vec2 u_c1=o_c1+swirl+vec2(0.5);
            vec4 c1=texture(cloud_texture,u_c1);
            // High-altitude faster wispy cirrus layer gliding smoothly above the main deck.
            float drift2=planet_spin+anim_time*0.0065+0.85+0.014*sin(anim_time*0.019)*sin(r_norm*4.0);
            vec2 o_c2=rot2(o,drift2);
            vec2 u_c2=o_c2-swirl*0.55+vec2(0.5);
            vec4 c2=texture(cloud_texture,u_c2);
            float cirrus_mod=smoothstep(0.38,0.74,fbm3(o_c2*15.0+vec2(sin(anim_time*0.035),cos(anim_time*0.022)-1.0)*0.8));
            float cov1=c1.a*smoothstep(0.05,0.42,dot(c1.rgb,vec3(0.3,0.59,0.11)));
            float cov2=c2.a*cirrus_mod*0.46;
            cloud_cover=clamp(cov1+cov2*(1.0-cov1*0.65),0.0,1.0);
            // Sun-offset cloud shadow cast onto oceans & continents underneath:
            // look sunward from the ground sample to see if an elevated cloud blocks sunlight.
            vec2 shadow_off=vec2(sun2.x,sun2.y)*0.0044*(0.45+0.55*(1.0-z))*limb_safe;
            vec2 o_sh=rot2(o+shadow_off,drift1);
            vec4 csh=texture(cloud_texture,o_sh+swirl+vec2(0.5));
            float sh_cov=clamp(csh.a*0.95,0.0,1.0);
            color*=1.0-0.36*sh_cov*light;
            // Warm twilight sunset/sunrise rim on clouds crossing the terminator.
            float twilight=exp(-pow((ndot-0.015)/0.075,2.0));
            vec3 lit_cloud=mix(c1.rgb,vec3(0.97,0.985,1.0),0.32+0.35*cov2);
            vec3 shaded_cloud=lit_cloud*(0.022+0.978*light);
            shaded_cloud+=vec3(1.0,0.52,0.24)*twilight*0.30*cloud_cover;
            earth_cloud_rgb=shaded_cloud;
            earth_cloud_alpha=cloud_cover*(0.24+0.76*light);
        }else{
            vec4 clouds=texture(cloud_texture,u);
            cloud_cover=clouds.a;
            earth_cloud_rgb=clouds.rgb*(0.03+0.97*light);
            earth_cloud_alpha=clouds.a*(0.32+0.68*light);
        }
    }
    if(has_night>0.5){
        vec3 night_rgb=max(texture(night_texture,u_base).rgb,vec3(0.0));
        float night_luma=dot(night_rgb,vec3(0.299,0.587,0.114));
        float night_mask=1.0-smoothstep(-0.02,0.08,ndot);
        // The 2048px plate contains 40,510 pixels at just 1/255. The old
        // exponent .32 lifted each to ~.34 before its direct RGB term. A soft
        // half-code floor keeps dim settlements, without amplifying that tail.
        float city_gate=smoothstep(0.5/255.0,3.0/255.0,night_luma);
        float signal=pow(max(night_luma-0.5/255.0,0.0),0.72)*city_gate;
        // Thick drifting clouds gently veil city lights underneath for realism.
        float city_atten=1.0-0.52*cloud_cover;
        color+=(night_rgb*vec3(1.0,0.42,0.08)*city_gate*night_mask*4.5+vec3(1.0,0.42,0.08)*signal*night_mask*0.85)*city_atten;
    }
    if(has_clouds>0.5){
        color=mix(color,earth_cloud_rgb,earth_cloud_alpha);
    }
    // A planet or moon inside another body's umbra keeps its texture but loses
    // direct sunlight.  Resolving this per fragment is what makes a partial phase
    // sweep a curved edge across the disc instead of darkening the whole sphere at
    // once; the sample carries its own surface depth, so the umbra edges bow the
    // way a real cylinder/sphere intersection does.
    if(occluder_count>0.5){
        vec3 surface_point=vec3(body_center_km+q_clamp*body_radius_km,z*body_radius_km);
        float visibility=occluded_fraction(surface_point,body_radius_km*(1.0-z));
        // Direct starlight dies inside the shadow; the body's own faint glow does
        // not, which is what a body seen inside another's shadow actually looks
        // like.  No special case forces it fully lit.
        color*=(0.045+0.955*visibility);
    }
    // Keep the authored surface visible to the physical limb.  The old
    // 1.0->0.82 fade erased the outer ~10% of the disc, which made the
    // atmospheric layer appear detached even when its radius was correct.
    float surface_alpha=has_texture>0.5?(tex.a*smoothstep(1.0,0.985,r2)):smoothstep(1.0,0.992,r_surf);
    // The atmosphere is a dedicated transparent layer submitted after every
    // planet layer.  Keeping it out of this opaque pass means the halo can
    // cover the whole sphere and still be ordered above clouds and night
    // lights instead of being baked into the surface colour.
    COLOR=vec4(color,surface_alpha);
}
)MF");}return shader;
}
Ref<Shader> atmosphere_shader(){
    Ref<Shader>& shader=shared_atmosphere_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform vec2 sun_direction=vec2(1.0,0.0);
uniform vec4 atmosphere_color=vec4(0.35,0.62,1.0,1.0);
uniform float atmosphere_strength=0.1;
uniform float surface_radius=0.909;
uniform float shell_scale=1.03;
uniform float anim_time=0.0;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
void fragment(){
    vec2 uv=uv_offset+UV*uv_scale;
    vec2 q=uv*2.0-1.0;float r=length(q);
    float outer=surface_radius*shell_scale;
    if(r>outer)discard;

    // Authored planet plates carry a transparent border; 0.909 of the quad is
    // the visible surface.  The shell therefore starts exactly on that limb
    // and reaches only a few percent into space, so the atmosphere reads as a
    // layer attached to the ground rather than a detached ring.
    float optical=clamp(atmosphere_strength/0.1,0.25,1.35);
    vec2 radial=q/max(r,1.0e-5);
    vec2 sun=normalize(sun_direction);
    // On the visible disc use the projected sphere normal, not the 2-D radial
    // direction.  radial is singular at the disc centre and produced a fan
    // where the day/night tint met; q·sun is well-defined and also matches the
    // planet surface terminator.  Outside the limb the radial direction is
    // still the correct tangent for the halo.
    bool inside=r<=surface_radius;
    float sun_side=inside?dot(q,sun):dot(radial,sun);
    // The sun-facing limb scatters the most light.  The night limb keeps only
    // a faint deep-blue airglow trace; it must not wash the dark side white.
    float day_curve=smoothstep(-0.03,0.07,sun_side);
    float illumination=0.08+0.92*day_curve;

    // t=0 at the ground, t=1 at the outer fringe.  A single smooth exponential
    // keeps the highest concentration on the surface and dilutes it steadily
    // outward; no second bright band is allowed to look like a detached ring.
    float t=clamp((r-surface_radius)/max(outer-surface_radius,1.0e-4),0.0,1.0);
    float contact=exp(-1.3*t);

    // Pale scattered light keeps every atmosphere visible above both the
    // bright day side and the dark limb while retaining the catalog hue.
    vec3 surface_col=mix(atmosphere_color.rgb,vec3(1.0),0.50);
    vec3 mid_col=mix(atmosphere_color.rgb,vec3(1.0),0.65);
    vec3 high_col=mix(atmosphere_color.rgb,vec3(1.0),0.82);
    vec3 halo_color=t<0.35?mix(surface_col,mid_col,t/0.35):mix(mid_col,high_col,(t-0.35)/0.65);
    // Dark-side atmosphere stays saturated and dim instead of taking the pale
    // day-side colour that previously read as a white halo.
    vec3 night_col=atmosphere_color.rgb*vec3(0.45,0.58,0.82);
    float lit=pow(day_curve,1.4);

    // Transparent veil across the sphere.  It is thinnest at the sub-solar
    // point and thickens toward the limb like a grazing sight line through
    // the atmosphere.
    float u=clamp(r/surface_radius,0.0,1.0);
    float limb_veil=pow(u,2.0);
    vec3 veil_color=mix(night_col,mix(mid_col,surface_col,limb_veil),lit);
    float veil_alpha=(0.060+0.42*limb_veil)*illumination*optical;

    // Outside the surface the same concentration diffuses into space and
    // reaches exactly zero alpha at the outer edge.
    float ang_atm=atan(q.y,q.x);
    float breath=0.985+0.015*sin(ang_atm*3.0-anim_time*0.16+r*5.0);
    float halo_alpha=0.35*exp(-1.8*t)*pow(max(1.0-t,0.0),1.5)*illumination*optical*breath;
    halo_color=mix(night_col,halo_color,lit);
    halo_color=mix(halo_color,vec3(0.75,0.88,1.0),contact*0.15*lit);

    COLOR=vec4(inside?veil_color:halo_color,clamp(inside?veil_alpha*breath:halo_alpha,0.0,0.92));
}
)MF");}return shader;
}
Ref<Shader> sun_shader(){
    Ref<Shader>& shader=shared_sun_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform float sun_spin=0.0;
uniform float anim_time=0.0;
uniform float emission=1.65;
uniform float detail=1.0;
uniform float close_up=0.0;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
float shash(vec2 p){p=fract(p*vec2(127.1,311.7));p+=dot(p,p+34.23);return fract(p.x*p.y);}
float snoise(vec2 p){
    vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(shash(i),shash(i+vec2(1.0,0.0)),f.x),mix(shash(i+vec2(0.0,1.0)),shash(i+vec2(1.0,1.0)),f.x),f.y);
}
float sfbm(vec2 p){
    float v=0.0,a=0.5;
    mat2 rot=mat2(vec2(0.8,-0.6),vec2(0.6,0.8));
    for(int i=0;i<3;i++){v+=a*snoise(p);p=rot*p*2.04+vec2(13.7,29.3);a*=0.5;}
    return v;
}
vec2 srot(vec2 v,float a){float c=cos(a),s=sin(a);return vec2(v.x*c-v.y*s,v.x*s+v.y*c);}
void fragment(){
    vec2 uv=uv_offset+UV*uv_scale;
    vec2 q=uv*2.0-1.0;float r2=dot(q,q);if(r2>1.0)discard;
    vec2 q_surf=q/0.9090909;
    float r=length(q_surf);
    float r2_surf=min(r*r,1.0);
    float z=sqrt(max(0.0,1.0-r2_surf));
    vec2 o=uv-vec2(0.5);
    float limb_safe=smoothstep(0.04,0.18,r)*smoothstep(0.995,0.84,r);
    // Differential solar rotation: equator rotates faster than poles.
    float diff_spin=sun_spin+anim_time*0.0075*(0.55+0.65*r2_surf);
    vec2 o_rot=srot(o,diff_spin);
    // Calm, massive plasma convection advection over the solar photosphere.
    float w1=sfbm(o_rot*13.0+vec2(anim_time*0.062,-anim_time*0.044))-0.5;
    float w2=sfbm(o_rot*21.0-vec2(anim_time*0.078,anim_time*0.056))-0.5;
    vec2 u=o_rot+vec2(w1,w2)*0.015*limb_safe+vec2(0.5);
    vec4 tex=texture(TEXTURE,u);
    // Dual counter-evolving convection granulation cells + magnetic active faculae.
    float cell_a=sfbm(o_rot*28.0+vec2(anim_time*0.105,anim_time*0.075));
    float cell_b=sfbm(o_rot*44.0-vec2(anim_time*0.135,-anim_time*0.092));
    float gran=0.55*cell_a+0.45*cell_b;
    float faculae=smoothstep(0.62,0.88,sfbm(o_rot*9.5+vec2(anim_time*0.032,-anim_time*0.040)))*(0.84+0.16*sin(anim_time*0.26+r*8.0));
    float limb=pow(max(z,0.0),0.38);
    // Fiery chromospheric turbulence along the solar limb.
    float ang=atan(o_rot.y,o_rot.x);
    float chromo=sfbm(vec2(ang*7.0+anim_time*0.095,r*12.0-anim_time*0.145));
    vec3 col=tex.rgb*(1.04+0.58*limb);
    col+=vec3(1.0,0.38,0.08)*(0.22+0.18*chromo)*pow(1.0-limb,1.5);
    col=mix(col,vec3(1.0,0.95,0.80),(0.08*detail*(gran-0.35)+0.16*faculae)*clamp(limb+0.25,0.0,1.0));
    col*=emission*(0.90+0.20*gran*clamp(detail,0.6,1.6));
    // Soft shoulder keeps the solar disc brilliant without clipping all
    // granulation to pure white at close range.  Close-up contrast restores
    // the orange/white separation that the wide-angle exposure compresses.
    col=col/(1.0+col*(0.45+0.20*close_up));
    float contrast=1.0+0.24*close_up;
    col=clamp((col-0.5)*contrast+0.5,0.0,1.0);
    float alpha=tex.a*smoothstep(1.0,0.985,r2);
    COLOR=vec4(col,alpha);
}
)MF");}return shader;
}
Ref<Shader> sun_glow_shader(){
    Ref<Shader>& shader=shared_sun_glow_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
render_mode blend_add, unshaded;
uniform vec3 tint=vec3(1.0,0.62,0.28);
uniform float intensity=1.0;
uniform float core_ratio=0.02;
uniform float close_up=0.0;
uniform float anim_time=0.0;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
float ghash(vec2 p){p=fract(p*vec2(123.34,456.21));p+=dot(p,p+45.32);return fract(p.x*p.y);}
float gnoise(vec2 p){
    vec2 i=floor(p),f=fract(p);f=f*f*(3.0-2.0*f);
    return mix(mix(ghash(i),ghash(i+vec2(1.0,0.0)),f.x),mix(ghash(i+vec2(0.0,1.0)),ghash(i+vec2(1.0,1.0)),f.x),f.y);
}
void fragment(){
    vec2 uv=uv_offset+UV*uv_scale;
    vec2 q=uv*2.0-1.0;float r=length(q);if(r>1.0)discard;
    float cr=max(core_ratio,0.008);
    float core=exp(-pow(r/cr,2.0)*1.25);
    float corona=pow(max(1.0-r,0.0),2.35)*0.55;
    float ang=atan(q.y,q.x);
    // Radially outward-flowing solar wind streamers + gently counter-rotating corona rays.
    vec2 dir=q/max(r,1e-4);
    float wind=0.65*gnoise(dir*4.2+vec2(r*5.5-anim_time*0.16,anim_time*0.07))+0.35*gnoise(dir*8.5-vec2(r*9.0-anim_time*0.24,-anim_time*0.09));
    float rays=0.52+0.26*pow(abs(sin(ang*6.0+0.8+anim_time*0.022)),9.0)+0.20*pow(abs(sin(ang*11.0-1.3-anim_time*0.016)),16.0);
    rays*=0.82+0.36*wind;
    // Dynamic chromospheric prominence collar right outside the solar limb (especially visible close-up).
    float collar=exp(-pow((r-cr*1.04)/max(cr*0.14,0.012),2.0))*(0.55+0.45*gnoise(dir*12.0+vec2(anim_time*0.14,-anim_time*0.10)));
    float pulse=0.97+0.03*sin(anim_time*0.28);
    float streak=exp(-abs(q.y)*64.0)*exp(-abs(q.x)*4.0)*0.35*pulse;
    float fade=1.0-0.80*close_up;
    float glow=(core*1.5+corona*rays+streak)*intensity*fade*pulse;
    vec3 col=tint*glow+vec3(1.0,0.88,0.68)*core*0.55*fade+vec3(1.0,0.36,0.10)*collar*(0.28+0.42*close_up);
    COLOR=vec4(col,1.0);
}
)MF");}return shader;
}
Ref<Shader> sun_flare_shader(){
    Ref<Shader>& shader=shared_sun_flare_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
render_mode blend_add, unshaded;
uniform vec2 sun_uv=vec2(0.5,0.5);
uniform float aspect=1.777;
uniform float intensity=1.0;
uniform float close_up=0.0;
uniform float anim_time=0.0;
uniform vec3 tint=vec3(1.0,0.62,0.28);
void fragment(){
    vec2 p=(UV-0.5)*vec2(aspect,1.0);
    vec2 s=(sun_uv-0.5)*vec2(aspect,1.0);
    vec2 v=p-s;float d=length(v);
    float shimmer=0.975+0.025*sin(anim_time*0.34);
    float halo=exp(-d*5.0)*0.10*shimmer;
    float streak=exp(-abs(v.y)*110.0)*exp(-abs(v.x)*7.0)*0.22*shimmer;
    float ang=atan(v.y,v.x);
    float rays=pow(abs(sin(ang*8.0+0.6+anim_time*0.012)),18.0)*exp(-d*4.0)*0.10*(0.96+0.04*sin(anim_time*0.45+ang*2.0));
    float ghost_fade=1.0-0.90*close_up;
    vec3 ghosts=vec3(0.0);
    for(int i=1;i<=3;i++){
        float t=float(i)*0.24;vec2 g=mix(s,vec2(0.0),t);float gd=length(p-g);
        float rad=0.013+0.006*float(i);float gv=exp(-pow(gd/rad,2.0))*0.055;
        vec3 gc=i==1?vec3(0.42,0.72,1.0):i==2?vec3(0.82,0.52,1.0):vec3(0.45,1.0,0.68);
        ghosts+=gc*gv;
    }
    float fade=(1.0-0.78*close_up)*intensity;
    vec3 col=(tint*(halo+streak+rays)+ghosts*ghost_fade)*fade;
    if(dot(col,col)<0.00001)discard;
    COLOR=vec4(col,1.0);
}
)MF");}return shader;
}
Ref<Shader> ring_shader(){
    Ref<Shader>& shader=shared_ring_shader;
    if(shader.is_null()){
        shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform vec2 shadow_dir=vec2(1.0,0.0);
uniform float shadow_width=0.0;
uniform float shadow_range=0.0;
uniform float shadow_strength=0.0;
uniform float anim_time=0.0;
uniform float ring_spin=0.0;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
void fragment(){
    vec2 uv=uv_offset+UV*uv_scale;
    vec2 local=uv*2.0-1.0;
    float rr=length(local);
    if(rr>1.0)discard;
    // Rotate only the ring texture lookup by +ring_spin (counter-clockwise prograde,
    // matching planet_shader) while keeping the CanvasItem quad axis-aligned and
    // viewport-clipped so Saturn's rings never vanish at extreme zoom.
    vec2 o_ring=uv-vec2(0.5);
    float cr=cos(ring_spin),sr=sin(ring_spin);
    vec2 u_ring=vec2(o_ring.x*cr-o_ring.y*sr,o_ring.x*sr+o_ring.y*cr)+vec2(0.5);
    if(u_ring.x<0.0||u_ring.x>1.0||u_ring.y<0.0||u_ring.y>1.0)discard;
    vec4 tex=texture(TEXTURE,u_ring);
    if(tex.a<=0.001)discard;
    float direction_length=max(length(shadow_dir),1.0e-5);
    vec2 direction=shadow_dir/direction_length;
    vec2 tangent=vec2(-direction.y,direction.x);
    float along=dot(local,direction);
    float across=abs(dot(local,tangent));
    float width=max(shadow_width,0.015);
    // Start the umbra at the planet limb, not on a flat line through its
    // centre.  The sqrt term makes a curved terminator edge; a small penumbra
    // keeps it soft but still visibly attached to the planet.
    float limb=sqrt(max(width*width-across*across,0.0));
    float penumbra=width*0.16;
    float start=smoothstep(limb-penumbra,limb+penumbra,along);
    float side=1.0-smoothstep(width*0.90,width*1.10,across);
    float range=max(shadow_range,width+0.02);
    float tail=range>1.20?1.0:1.0-smoothstep(range*0.75,range,along);
    float shade=clamp(shadow_strength,0.0,1.0)*start*side*tail;
    // Delicate Keplerian differential ice-ringlet density wave & sparkle on sunlit side.
    float ang=atan(local.y,local.x)+ring_spin;
    float kep_rate=0.085/max(rr,0.35);
    float wave=0.962+0.038*sin(ang*8.0+anim_time*kep_rate+rr*28.0)*sin(rr*64.0-anim_time*0.07);
    vec3 color=tex.rgb*mix(wave,1.0,shade)*(1.0-0.90*shade);
    COLOR=vec4(color,tex.a);
}
)MF");
    }
    return shader;
}
Ref<Shader> procedural_ring_shader(){
    if(shared_procedural_ring_shader.is_null()){
        shared_procedural_ring_shader.instantiate();
        shared_procedural_ring_shader->set_code(String::utf8(planetary_rings::shader_code()));
    }
    return shared_procedural_ring_shader;
}
Ref<Shader> shadow_cone_shader(){
    Ref<Shader>& shader=shared_shadow_cone_shader;
    if(shader.is_null()){
        shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform float strength=1.0;
uniform float start_px=0.0;
uniform float fade_px=2.0;
uniform float length_px=1.0;
void fragment(){
    // UV.x runs from the planet centre to the SOI boundary; UV.y is across the
    // umbra. Soft sides and tail avoid a hard black beam while keeping the
    // anti-sunward direction readable on every planet. Start is measured in
    // pixels so the planet's own disc is never covered by the overlay.
    float across=abs(UV.y-0.5)*2.0;
    float edge=1.0-smoothstep(0.62,1.0,across);
    float start=smoothstep(start_px,start_px+max(1.0,fade_px),UV.x*length_px);
    float tail=1.0-smoothstep(0.90,1.0,UV.x);
    float alpha=0.24*strength*edge*start*tail;
    COLOR=vec4(0.008,0.012,0.025,alpha);
}
)MF");
    }
    return shader;
}
std::map<std::string,Ref<ShaderMaterial>> planet_materials;
std::map<size_t,Ref<ShaderMaterial>> atmosphere_materials;
std::map<std::string,Ref<ShaderMaterial>> night_materials;
std::map<std::string,Ref<ShaderMaterial>> cloud_materials;
std::map<size_t,Ref<ShaderMaterial>> sun_surface_materials;
std::map<size_t,Ref<ShaderMaterial>> sun_glow_materials;
std::map<size_t,Ref<ShaderMaterial>> sun_flare_materials;
std::map<size_t,Ref<ShaderMaterial>> ring_materials;
std::map<size_t,Ref<ShaderMaterial>> shadow_cone_materials;
Ref<Shader> cloud_planet_shader(){
    Ref<Shader>& shader=shared_cloud_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform vec2 sun_direction=vec2(1.0,0.0);
void fragment(){
    vec2 q=UV*2.0-1.0;float r2=dot(q,q);if(r2>1.0)discard;
    float z=sqrt(max(0.0,1.0-r2));vec3 n=normalize(vec3(q.x,-q.y,z));
    float ndot=dot(n,normalize(vec3(sun_direction.x,-sun_direction.y,0.0)));
    float light=smoothstep(-0.02,0.12,ndot);vec4 tex=texture(TEXTURE,UV);
    float coverage=tex.a*smoothstep(0.004,0.08,dot(tex.rgb,vec3(0.299,0.587,0.114)));
    float alpha=coverage*(0.08+0.42*light);
    COLOR=vec4(vec3(0.88,0.92,0.98)*(0.65+0.35*light),alpha);
}
)MF");}return shader;
}
Ref<Shader> night_planet_shader(){
    Ref<Shader>& shader=shared_night_shader;
    if(shader.is_null()){shader.instantiate();shader->set_code(R"MF(shader_type canvas_item;
uniform vec2 sun_direction=vec2(1.0,0.0);
void fragment(){
    vec2 q=UV*2.0-1.0;float r2=dot(q,q);if(r2>1.0)discard;
    float z=sqrt(max(0.0,1.0-r2));vec3 n=normalize(vec3(q.x,-q.y,z));
    float ndot=dot(n,normalize(vec3(sun_direction.x,-sun_direction.y,0.0)));
    float night_mask=1.0-smoothstep(-0.02,0.08,ndot);
    vec4 tex=texture(TEXTURE,UV);float luma=dot(tex.rgb,vec3(0.299,0.587,0.114));
    float city_gate=smoothstep(0.5/255.0,3.0/255.0,luma);
    float signal=city_gate*pow(max(luma-0.5/255.0,0.0),0.72);
    COLOR=vec4(tex.rgb*vec3(1.0,0.42,0.08)*4.5*city_gate*night_mask,tex.a*signal*night_mask);
}
)MF");}return shader;
}
void celestial_planet_cleanup_internal(){planet_materials.clear();atmosphere_materials.clear();night_materials.clear();cloud_materials.clear();sun_surface_materials.clear();sun_glow_materials.clear();sun_flare_materials.clear();ring_materials.clear();shadow_cone_materials.clear();shared_planet_shader=Ref<Shader>();shared_atmosphere_shader=Ref<Shader>();shared_night_shader=Ref<Shader>();shared_cloud_shader=Ref<Shader>();shared_sun_shader=Ref<Shader>();shared_sun_glow_shader=Ref<Shader>();shared_sun_flare_shader=Ref<Shader>();shared_ring_shader=Ref<Shader>();shared_shadow_cone_shader=Ref<Shader>();}
constexpr double kAuthoredLimbRatio=10.0/11.0; // 0.9090909: measured opaque disc radius in every authored planet/star plate.
struct ClippedQuad{
    bool visible=false;
    Rect2 screen_rect;
    Vector2 uv_offset;
    Vector2 uv_scale;
};
// Intersects [center - half_extent, center + half_extent] against the viewport in
// double precision so zooming arbitrarily deep into the Sun, Saturn's rings, or any
// planet never overflows float32 vertex coordinates, never hits GPU guard-band limits,
// and never gets culled when the body's center pans off-screen.
ClippedQuad clip_quad_to_viewport(Vec2d center,double half_extent,double view_w,double view_h,double margin=8.0){
    ClippedQuad out;
    if(!std::isfinite(center.x)||!std::isfinite(center.y)||!(half_extent>0.0)||!std::isfinite(half_extent))return out;
    const double qx0=center.x-half_extent,qy0=center.y-half_extent;
    const double qx1=center.x+half_extent,qy1=center.y+half_extent;
    const double x0=std::max(qx0,-margin),y0=std::max(qy0,-margin);
    const double x1=std::min(qx1,view_w+margin),y1=std::min(qy1,view_h+margin);
    if(!(x1>x0)||!(y1>y0))return out;
    const double inv_size=1.0/(half_extent*2.0);
    out.visible=true;
    out.screen_rect=Rect2(Vector2(float(x0),float(y0)),Vector2(float(x1-x0),float(y1-y0)));
    out.uv_offset=Vector2(float((x0-qx0)*inv_size),float((y0-qy0)*inv_size));
    out.uv_scale=Vector2(float((x1-x0)*inv_size),float((y1-y0)*inv_size));
    return out;
}
void draw_atmosphere_glow(MoonFlightCanvas* view,Vec2d center,double radius,double sun_angle,Color tint,float profile_strength,float anim_time){
    if(!(radius>=7.)||tint.a<=0.)return;
    const auto view_size=view->get_size();
    const double quad_radius=radius/kAuthoredLimbRatio;
    const auto clipped=clip_quad_to_viewport(center,quad_radius,view_size.x,view_size.y);
    if(!clipped.visible)return;
    auto* rs=RenderingServer::get_singleton();const size_t index=view->celestial_planet_item_cursor++;
    if(index==view->celestial_planet_items.size()){auto item=rs->canvas_item_create();rs->canvas_item_set_parent(item,view->get_canvas_item());rs->canvas_item_set_draw_behind_parent(item,false);view->celestial_planet_items.push_back(item);}
    auto item=view->celestial_planet_items[index];rs->canvas_item_clear(item);rs->canvas_item_set_visible(item,true);
    Ref<ShaderMaterial> material;auto it=atmosphere_materials.find(index);if(it==atmosphere_materials.end()){material.instantiate();material->set_shader(atmosphere_shader());atmosphere_materials.emplace(index,material);}else material=it->second;
    material->set_shader_parameter("sun_direction",Vector2(float(std::cos(sun_angle)),float(std::sin(sun_angle))));material->set_shader_parameter("atmosphere_color",tint);
    // The shader owns the whole transparent shell: a veil over the visible
    // surface plus an attached halo that decays outward.  Quad half-size is
    // compensated by 1/kAuthoredLimbRatio so surface_radius=kAuthoredLimbRatio
    // lands on the exact physical body radius (radius_km * scale).
    material->set_shader_parameter("atmosphere_strength",profile_strength);material->set_shader_parameter("surface_radius",float(kAuthoredLimbRatio));material->set_shader_parameter("shell_scale",1.03f);material->set_shader_parameter("anim_time",anim_time);
    material->set_shader_parameter("uv_offset",clipped.uv_offset);material->set_shader_parameter("uv_scale",clipped.uv_scale);
    rs->canvas_item_set_material(item,material->get_rid());rs->canvas_item_set_transform(item,Transform2D(0.0f,Vector2()));
    rs->canvas_item_set_z_index(item,0);
    rs->canvas_item_set_draw_index(item,30);
    rs->canvas_item_add_rect(item,clipped.screen_rect,Color(1,1,1,1));
}
void begin_planet_layers(MoonFlightCanvas* view){auto* rs=RenderingServer::get_singleton();for(auto item:view->celestial_planet_items){rs->canvas_item_clear(item);rs->canvas_item_set_visible(item,false);}view->celestial_planet_item_cursor=0;}
struct ShadowCaster{
    std::string id;
    Vec2d origin,dir;
    double width=0,range=0;
};
// One occluding body as the fragment shader needs it: where it is, how big it
// is, and how far along the shadow axis it sits from the star.  Everything is in
// world kilometres and the star is the origin of the frame, so the differences
// stay small enough to be exact in a float at any catalog distance.
struct OccluderSlot{
    Vec2d center;
    double radius_km=0;
};
constexpr int max_shadow_occluders=5;
struct OccluderSet{
    OccluderSlot slots[max_shadow_occluders];
    int count=0;
    Vec2d star_center;
    double star_radius_km=0;
};

std::vector<ShadowCaster> shadow_casters(MoonFlightApp* app,double t){
    std::vector<ShadowCaster> out;const auto sun=position(celestial_root_id(),t);
    for(const auto& definition:celestial_bodies()){
        if(definition.parent.empty()||!(definition.soi_radius_km>0.)||!(definition.radius_km>0.))continue;
        const auto origin=position(definition.id,t);const auto anti=origin-sun;const double length=std::hypot(anti.x,anti.y);
        if(!(length>1e-9)||!std::isfinite(length))continue;
        out.push_back({definition.id,origin,{anti.x/length,anti.y/length},definition.radius_km,definition.soi_radius_km});
    }
    return out;
}
// Gather the bodies that can actually shadow `receiver`.  The old code answered
// this with one sample at the receiver's centre and then multiplied the whole
// disc by that single number, which is why a body entering another body's shadow
// went dark all at once instead of showing a shadow edge sweeping across it.
// Here every occluder that sits on the star's side of the receiver goes into a
// short list and the shader resolves the geometry per fragment.
//
// Candidates are ordered by the angular size they subtend at the receiver, so if
// the catalog ever offers more than the slot budget the ones that dominate win.
OccluderSet collect_occluders(const std::vector<ShadowCaster>& casters,const Vec2d& receiver,const std::string& receiver_id,const Vec2d& star_center,double star_radius_km){
    OccluderSet set;
    set.star_center=star_center;
    set.star_radius_km=star_radius_km;
    struct Candidate{OccluderSlot slot;double weight;};
    std::vector<Candidate> candidates;
    candidates.reserve(casters.size());
    for(const auto& caster:casters){
        if(caster.id==receiver_id)continue;
        if(!(caster.width>0))continue;
        // A body can only block the receiver's light when it lies between the
        // receiver and the star.  Measured from the receiver, the occluder must be
        // on the star's side and nearer than the star; testing from the occluder
        // instead would reject the very case that matters, because at full Moon
        // Earth and the star sit on opposite sides of it.
        const auto to_star_from_receiver=star_center-receiver;
        const auto to_occluder_from_receiver=caster.origin-receiver;
        const double star_distance=to_star_from_receiver.length();
        if(!(star_distance>1e-9))continue;
        const double toward_star=to_occluder_from_receiver.dot(to_star_from_receiver)/star_distance;
        if(!(toward_star>0)||!(toward_star<star_distance*0.999))continue;
        const double gap=(caster.origin-receiver).length();
        if(!(gap>1e-9))continue;
        const double weight=caster.width/gap;
        if(!std::isfinite(weight)||weight<=0)continue;
        candidates.push_back({OccluderSlot{caster.origin,caster.width},weight});
    }
    std::sort(candidates.begin(),candidates.end(),[](const Candidate& a,const Candidate& b){return a.weight>b.weight;});
    for(const auto& candidate:candidates){
        if(set.count>=max_shadow_occluders)break;
        set.slots[set.count++]=candidate.slot;
    }
    return set;
}
RID next_celestial_item(MoonFlightCanvas* view){
    auto* rs=RenderingServer::get_singleton();const size_t index=view->celestial_planet_item_cursor++;
    if(index==view->celestial_planet_items.size()){auto item=rs->canvas_item_create();rs->canvas_item_set_parent(item,view->get_canvas_item());rs->canvas_item_set_draw_behind_parent(item,false);view->celestial_planet_items.push_back(item);}
    auto item=view->celestial_planet_items[index];rs->canvas_item_clear(item);rs->canvas_item_set_visible(item,true);return item;
}
void draw_shadow_cones(MoonFlightApp* app,MoonFlightCanvas* view,const celestial_map::Projection& camera,const std::vector<ShadowCaster>& casters){
    auto* rs=RenderingServer::get_singleton();const double scale=camera.scale(),max_dim=std::max(camera.width,camera.height);
    for(const auto& caster:casters){
        const double half=caster.width*scale;double length=caster.range*scale;
        if(!(length>12.)||!(half>0.4))continue;
        length=std::min(length,max_dim*4.);
        const double body_fraction=half/std::max(1e-9,length);
        if(body_fraction>=0.98)continue;
        const auto world_at=camera.project(caster.origin);
        if(!camera.visible(world_at,std::max(half,8.0),std::max(length*.55,32.0)))continue;
        const auto at=point(world_at);
        const size_t index=view->celestial_planet_item_cursor;auto item=next_celestial_item(view);
        Ref<ShaderMaterial> material;auto found=shadow_cone_materials.find(index);
        if(found==shadow_cone_materials.end()){material.instantiate();material->set_shader(shadow_cone_shader());shadow_cone_materials.emplace(index,material);}else material=found->second;
        material->set_shader_parameter("strength",1.0f);
        material->set_shader_parameter("start_px",float(half));
        material->set_shader_parameter("fade_px",float(std::max(2.0,half*.10)));
        material->set_shader_parameter("length_px",float(length));
        const double angle=std::atan2(-caster.dir.y,caster.dir.x);
        rs->canvas_item_set_material(item,material->get_rid());
        rs->canvas_item_set_transform(item,Transform2D(float(angle),at));
        rs->canvas_item_set_z_index(item,0);
        rs->canvas_item_set_draw_index(item,10);
        rs->canvas_item_add_rect(item,Rect2(0.f,float(-half),float(length),float(half*2.)),Color(1,1,1,1));
    }
}
struct SunRender{
    bool visible=false;
    Vec2d screen_d;
    Vector2 screen;
    double core=0,extent=0,close=0;
};
SunRender sun_render(MoonFlightApp* app,const celestial_map::Projection& camera){
    const auto root=celestial_root_id();const auto& d=require_celestial_body(root);
    const auto screen=camera.project(position(root,app->sim->time));
    const double physical=d.radius_km*camera.scale();
    SunRender sun;sun.screen_d=screen;sun.screen=point(screen);
    // Let the solar disc grow continuously with zoom without an upper clamp:
    // draw_sun clips both corona and photosphere quads against the viewport in
    // double precision, so zooming into the Sun's limb never shrinks, detaches,
    // or culls the star.
    sun.core=std::max(1.5,physical);
    sun.extent=std::max(300.0,sun.core*4.5);
    const double sun_quad=sun.core/kAuthoredLimbRatio;
    sun.visible=camera.visible(screen,std::max(sun.extent,sun_quad),32.0);
    sun.close=std::clamp((sun.core-110.0)/540.0,0.0,1.0);
    return sun;
}
float effective_celestial_anim_time(MoonFlightApp* app){
    const auto mode=text(app->preferences,"celestialEffects","high");
    if(mode=="off")return 0.0f;
    const double raw_time=double(app->get_meta("celestial_anim_time",0.0));
    return float(mode=="standard"?raw_time*0.5:raw_time);
}
void draw_sun(MoonFlightApp* app,MoonFlightCanvas* view,const SunRender& sun){
    auto* rs=RenderingServer::get_singleton();
    const auto view_size=view->get_size();
    const auto texture=app->planet_texture("sun",sun.core);
    const auto quality=text(app->preferences,"textureQuality","auto");
    const float detail=quality=="5x"?1.45f:quality=="high"?1.15f:0.85f;
    const auto root=celestial_root_id();
    const float anim_time=effective_celestial_anim_time(app);
    // A wide additive corona sits behind the disc; viewport-clipped in double precision.
    const auto glow_clip=clip_quad_to_viewport(sun.screen_d,sun.extent,view_size.x,view_size.y);
    if(glow_clip.visible){
        const size_t glow_index=view->celestial_planet_item_cursor;
        auto glow=next_celestial_item(view);
        Ref<ShaderMaterial> glow_material;auto glow_found=sun_glow_materials.find(glow_index);
        if(glow_found==sun_glow_materials.end()){glow_material.instantiate();glow_material->set_shader(sun_glow_shader());sun_glow_materials.emplace(glow_index,glow_material);}else glow_material=glow_found->second;
        glow_material->set_shader_parameter("core_ratio",float(sun.core/std::max(1.0,sun.extent)));
        glow_material->set_shader_parameter("close_up",float(sun.close));
        glow_material->set_shader_parameter("intensity",float(std::max(0.16,1.0-0.86*sun.close)));
        glow_material->set_shader_parameter("anim_time",anim_time);
        glow_material->set_shader_parameter("uv_offset",glow_clip.uv_offset);
        glow_material->set_shader_parameter("uv_scale",glow_clip.uv_scale);
        rs->canvas_item_set_material(glow,glow_material->get_rid());
        rs->canvas_item_set_transform(glow,Transform2D(0.0f,Vector2()));
        rs->canvas_item_set_z_index(glow,0);
        rs->canvas_item_set_draw_index(glow,15);
        rs->canvas_item_add_rect(glow,glow_clip.screen_rect,Color(1,1,1,1));
    }
    const double sun_quad=sun.core/kAuthoredLimbRatio;
    const auto surface_clip=clip_quad_to_viewport(sun.screen_d,sun_quad,view_size.x,view_size.y);
    if(!surface_clip.visible)return;
    const size_t surface_index=view->celestial_planet_item_cursor;
    auto surface=next_celestial_item(view);
    if(!texture.is_valid()||!texture->get_rid().is_valid()){
        rs->canvas_item_set_visible(surface,false);
        view->draw_circle(sun.screen,float(std::min(sun.core,std::max(double(view_size.x),double(view_size.y))*16.0)),Color(1.0,0.78,0.38));
        return;
    }
    Ref<ShaderMaterial> surface_material;auto surface_found=sun_surface_materials.find(surface_index);
    if(surface_found==sun_surface_materials.end()){surface_material.instantiate();surface_material->set_shader(sun_shader());sun_surface_materials.emplace(surface_index,surface_material);}else surface_material=surface_found->second;
    surface_material->set_shader_parameter("sun_spin",float(celestial_spin_angle(root,app->sim->time)));
    surface_material->set_shader_parameter("anim_time",anim_time);
    surface_material->set_shader_parameter("emission",float(1.25-0.43*sun.close));
    surface_material->set_shader_parameter("detail",detail*(1.0f+0.35f*float(sun.close)));
    surface_material->set_shader_parameter("close_up",float(sun.close));
    surface_material->set_shader_parameter("uv_offset",surface_clip.uv_offset);
    surface_material->set_shader_parameter("uv_scale",surface_clip.uv_scale);
    rs->canvas_item_set_material(surface,surface_material->get_rid());
    rs->canvas_item_set_transform(surface,Transform2D(0.0f,Vector2()));
    rs->canvas_item_set_z_index(surface,0);
    rs->canvas_item_set_draw_index(surface,20);
    rs->canvas_item_add_texture_rect(surface,surface_clip.screen_rect,texture->get_rid(),false,Color(1,1,1,1));
}
void draw_sun_flare(MoonFlightApp* app,MoonFlightCanvas* view,const SunRender& sun,const celestial_map::Projection& camera){
    if(!sun.visible)return;const double intensity=1.0-0.82*sun.close;if(intensity<=0.015)return;
    const size_t index=view->celestial_planet_item_cursor;auto item=next_celestial_item(view);
    Ref<ShaderMaterial> material;auto found=sun_flare_materials.find(index);
    if(found==sun_flare_materials.end()){material.instantiate();material->set_shader(sun_flare_shader());sun_flare_materials.emplace(index,material);}else material=found->second;
    material->set_shader_parameter("sun_uv",Vector2(float(sun.screen.x/std::max(1.0,camera.width)),float(sun.screen.y/std::max(1.0,camera.height))));
    material->set_shader_parameter("aspect",float(camera.width/std::max(1.0,camera.height)));
    material->set_shader_parameter("intensity",float(intensity));
    material->set_shader_parameter("close_up",float(sun.close));
    material->set_shader_parameter("anim_time",effective_celestial_anim_time(app));
    auto* rs=RenderingServer::get_singleton();
    rs->canvas_item_set_material(item,material->get_rid());
    rs->canvas_item_set_transform(item,Transform2D(0.0f,Vector2()));
    rs->canvas_item_set_z_index(item,0);
    rs->canvas_item_set_draw_index(item,40);
    rs->canvas_item_add_rect(item,Rect2(Vector2(),Vector2(float(camera.width),float(camera.height))),Color(1,1,1,1));
}
void draw_sun_label(MoonFlightApp* app,MoonFlightCanvas* view,const SunRender& sun){
    if(!sun.visible||sun.core>70.)return;
    const auto caption=app->tr_text("太阳");
    const auto extent=app->ui_font->get_string_size(caption,HORIZONTAL_ALIGNMENT_LEFT,-1,12);
    const Vector2 at(sun.screen.x-extent.x*.5,sun.screen.y+std::max(6.0,sun.core)+5.);
    view->draw_string(app->ui_font,at,caption,HORIZONTAL_ALIGNMENT_LEFT,120,12,Color(1.0,.90,.72,.88));
}
Ref<ImageTexture> saturn_radial_palette;
Ref<ImageTexture> saturn_palette_texture(){
    if(saturn_radial_palette.is_null()){
        PackedByteArray rgba;rgba.resize(planetary_rings::SATURN_RADIAL_RGBA.size());
        std::copy(planetary_rings::SATURN_RADIAL_RGBA.begin(),planetary_rings::SATURN_RADIAL_RGBA.end(),rgba.ptrw());
        auto image=Image::create_from_data(4096,1,false,Image::FORMAT_RGBA8,rgba);image->generate_mipmaps();
        saturn_radial_palette=ImageTexture::create_from_image(image);
    }
    return saturn_radial_palette;
}
void draw_procedural_ring(MoonFlightApp* app,MoonFlightCanvas* view,const std::string& id,Vec2d center,double radius,double shadow_width,double shadow_range,Vec2d shadow_direction,double shadow_strength){
    const auto& definition=require_celestial_body(id);
    const double outer=planetary_rings::outer_radius(id),extent=radius*outer/definition.radius_km;
    const auto size=view->get_size();const auto clipped=clip_quad_to_viewport(center,extent,size.x,size.y);
    if(!clipped.visible)return;
    auto* rs=RenderingServer::get_singleton();const size_t index=view->celestial_planet_item_cursor;auto item=next_celestial_item(view);
    Ref<ShaderMaterial> material;auto found=ring_materials.find(index);
    if(found==ring_materials.end()){material.instantiate();ring_materials.emplace(index,material);}else material=found->second;
    material->set_shader(procedural_ring_shader());
    PackedColorArray data,colors,gap_data;data.resize(16);colors.resize(16);gap_data.resize(8);
    const auto& bands=planetary_rings::bands(id);const auto& gaps=planetary_rings::gaps(id);
    for(size_t i=0;i<bands.size();++i){const auto& band=bands[i];data.set(int(i),Color(float(band.inner),float(band.outer),float(band.optical_depth),float(band.eccentricity)));colors.set(int(i),Color(float(band.color[0]),float(band.color[1]),float(band.color[2]),float(band.width_variation)));}
    for(size_t i=0;i<gaps.size();++i)gap_data.set(int(i),Color(float(gaps[i].inner),float(gaps[i].outer),0,0));
    material->set_shader_parameter("outer_km",float(outer));
    material->set_shader_parameter("band_count",int(bands.size()));material->set_shader_parameter("bands",data);material->set_shader_parameter("band_colors",colors);
    material->set_shader_parameter("gap_count",int(gaps.size()));material->set_shader_parameter("gaps",gap_data);
    material->set_shader_parameter("icy",id=="saturn");
    if(id=="saturn")material->set_shader_parameter("radial_palette",saturn_palette_texture());
    material->set_shader_parameter("uv_offset",clipped.uv_offset);material->set_shader_parameter("uv_scale",clipped.uv_scale);
    material->set_shader_parameter("shadow_dir",Vector2(float(shadow_direction.x),float(shadow_direction.y)));
    material->set_shader_parameter("shadow_width",float(shadow_width/std::max(1e-9,extent)));
    material->set_shader_parameter("shadow_range",float(shadow_range/std::max(1e-9,extent)));
    material->set_shader_parameter("shadow_strength",float(shadow_strength));
    rs->canvas_item_set_material(item,material->get_rid());rs->canvas_item_set_transform(item,Transform2D(0.f,Vector2()));
    rs->canvas_item_set_z_index(item,0);rs->canvas_item_set_draw_index(item,19);
    rs->canvas_item_add_rect(item,clipped.screen_rect,Color(1,1,1,1));
}
void draw_ring(MoonFlightApp* app,MoonFlightCanvas* view,const std::string& id,Vec2d center,double radius,double spin,const Ref<Texture2D>& texture,double shadow_width,double shadow_range,Vec2d shadow_direction,double shadow_strength){
    if(!texture.is_valid()||!texture->get_rid().is_valid())return;
    // Physical NASA Saturn main ring scale: A-ring outer edge = 136,775 km,
    // Cassini Division = 117,580-122,170 km, C-ring inner edge = 74,658 km.
    // In saturn_rings_*.png the opaque A-ring outer edge sits at r_tex = 0.940
    // (Cassini Division at 0.830), so mapping r_tex = 0.940 -> 136,775 km places
    // every ring band, Cassini gap, and inner clearance on its real physical scale.
    const auto& def=require_celestial_body(id);
    constexpr double kSaturnARingOuterKm=136775.0;
    constexpr double kRingTextureOuterEdge=0.940;
    const double ring_outer_ratio=id=="saturn"?(kSaturnARingOuterKm/std::max(1.0,def.radius_km)):2.35;
    const double extent=radius*ring_outer_ratio/kRingTextureOuterEdge;
    const auto view_size=view->get_size();
    const auto clipped=clip_quad_to_viewport(center,extent,view_size.x,view_size.y);
    if(!clipped.visible)return;
    auto* rs=RenderingServer::get_singleton();const size_t index=view->celestial_planet_item_cursor;auto item=next_celestial_item(view);
    Ref<ShaderMaterial> material;auto found=ring_materials.find(index);
    if(found==ring_materials.end()){material.instantiate();material->set_shader(ring_shader());ring_materials.emplace(index,material);}else material=found->second;
    // Ring spin is applied inside ring_shader on the texture lookup while keeping
    // the quad axis-aligned and viewport-clipped, so shadow_direction stays directly
    // in screen space (+X right, +Y down) and rings never vanish at extreme zoom.
    material->set_shader_parameter("shadow_dir",Vector2(float(shadow_direction.x),float(shadow_direction.y)));
    material->set_shader_parameter("shadow_width",float(shadow_width/std::max(1e-9,extent)));
    material->set_shader_parameter("shadow_range",float(shadow_range/std::max(1e-9,extent)));
    material->set_shader_parameter("shadow_strength",float(shadow_strength));
    material->set_shader_parameter("anim_time",effective_celestial_anim_time(app));
    material->set_shader_parameter("ring_spin",float(spin));
    material->set_shader_parameter("uv_offset",clipped.uv_offset);
    material->set_shader_parameter("uv_scale",clipped.uv_scale);
    rs->canvas_item_set_material(item,material->get_rid());
    rs->canvas_item_set_transform(item,Transform2D(0.0f,Vector2()));
    rs->canvas_item_set_z_index(item,0);
    rs->canvas_item_set_draw_index(item,20);
    rs->canvas_item_add_texture_rect(item,clipped.screen_rect,texture->get_rid(),false,Color(1,1,1,1));
}
void draw_program_planet(MoonFlightApp* app,MoonFlightCanvas* view,const std::string& id,Vec2d center,double radius,double spin,const Ref<Texture2D>& texture,const Ref<Texture2D>& night,const Ref<Texture2D>& clouds,Color base,const OccluderSet& occluders){
    const auto view_size=view->get_size();
    const double quad_radius=radius/kAuthoredLimbRatio;
    const auto clipped=clip_quad_to_viewport(center,quad_radius,view_size.x,view_size.y);
    if(!clipped.visible)return;
    auto* rs=RenderingServer::get_singleton();size_t index=view->celestial_planet_item_cursor++;
    if(index==view->celestial_planet_items.size()){auto item=rs->canvas_item_create();rs->canvas_item_set_parent(item,view->get_canvas_item());rs->canvas_item_set_draw_behind_parent(item,false);view->celestial_planet_items.push_back(item);}
    auto item=view->celestial_planet_items[index];rs->canvas_item_clear(item);rs->canvas_item_set_visible(item,true);
    // The opaque body stays on the base layer.  The atmosphere item created
    // immediately afterwards owns the transparent top layer.
    rs->canvas_item_set_z_index(item,0);
    rs->canvas_item_set_draw_index(item,20);
    const bool has_tex=texture.is_valid()&&texture->get_rid().is_valid();
    if(!has_tex&&radius<6.0){
        // Keep tiny sub-6px overview dots crisp, bright, and cheap.
        rs->canvas_item_set_visible(item,false);
        view->draw_circle(point(center),float(radius),base);
        return;
    }
    // Use the shared viewport-clipped ShaderMaterial for BOTH textured and
    // procedural bodies so all 25 bodies get exact spherical day/night lighting,
    // eclipse umbra, and infinite zoom without ever overflowing CanvasItem bounds.
    const auto star=body(celestial_root_id(),app->sim->time),body_now=body(id,app->sim->time);
    const Vec2d sun_vector{star.x-body_now.x,star.y-body_now.y};
    // Keep the illumination tied to the real Sun-to-body direction.  Planet
    // spin belongs in the texture lookup only; folding it into the light
    // angle would rotate the terminator around the globe as the day passes.
    const double sun_angle=std::atan2(-sun_vector.y,sun_vector.x);
    Ref<ShaderMaterial> material;
    auto material_it=planet_materials.find(id);
    if(material_it==planet_materials.end()){
        material.instantiate();
        material->set_shader(planet_shader());
        planet_materials.emplace(id,material);
    }else material=material_it->second;
    const bool fx_enabled=text(app->preferences,"celestialEffects","high")!="off";
    const int dynamic_mode=!fx_enabled?0:(id=="earth"?1:id=="jupiter"?2:id=="saturn"?3:id=="venus"?4:(id=="uranus"||id=="neptune")?5:(id=="mars"||id=="titan")?6:0);
    material->set_shader_parameter("planet_spin",float(spin));
    material->set_shader_parameter("anim_time",effective_celestial_anim_time(app));
    material->set_shader_parameter("dynamic_mode",dynamic_mode);
    material->set_shader_parameter("uv_offset",clipped.uv_offset);
    material->set_shader_parameter("uv_scale",clipped.uv_scale);
    material->set_shader_parameter("sun_direction",Vector2(float(std::cos(sun_angle)),float(std::sin(sun_angle))));
    material->set_shader_parameter("base_tint",base);
    material->set_shader_parameter("has_texture",has_tex?1.0f:0.0f);
    material->set_shader_parameter("has_night",has_tex&&night.is_valid()?1.0f:0.0f);
    material->set_shader_parameter("has_clouds",has_tex&&clouds.is_valid()?1.0f:0.0f);
    material->set_shader_parameter("self_illuminated",id==celestial_root_id()?1.0f:0.0f);
    // The occluders arrive already filtered to the bodies that can actually block
    // this receiver's light, ordered by how much sky they cover.
    material->set_shader_parameter("occluder_count",float(occluders.count));
    material->set_shader_parameter("star_radius_km",float(occluders.star_radius_km));
    // The occlusion frame measures everything from the star, so the receiver's
    // centre is stored relative to it as well.
    const auto& receiver_definition=require_celestial_body(id);
    material->set_shader_parameter("body_radius_km",float(receiver_definition.radius_km));
    material->set_shader_parameter("body_center_km",Vector2(float(body_now.x-occluders.star_center.x),float(body_now.y-occluders.star_center.y)));
    static const char* center_names[max_shadow_occluders]={"occluder_center_slot_0","occluder_center_slot_1","occluder_center_slot_2","occluder_center_slot_3","occluder_center_slot_4"};
    static const char* radius_names[max_shadow_occluders]={"occluder_radius_slot_0","occluder_radius_slot_1","occluder_radius_slot_2","occluder_radius_slot_3","occluder_radius_slot_4"};
    for(int i=0;i<max_shadow_occluders;++i){
        const bool used=i<occluders.count;
        material->set_shader_parameter(center_names[i],used?Vector2(float(occluders.slots[i].center.x-occluders.star_center.x),float(occluders.slots[i].center.y-occluders.star_center.y)):Vector2());
        material->set_shader_parameter(radius_names[i],used?float(occluders.slots[i].radius_km):0.0f);
    }
    const auto quality=text(app->preferences,"textureQuality","auto");material->set_shader_parameter("procedural_detail",quality=="5x"?5.0f:quality=="high"?2.0f:1.0f);
    if(has_tex&&night.is_valid())material->set_shader_parameter("night_texture",night);
    if(has_tex&&clouds.is_valid())material->set_shader_parameter("cloud_texture",clouds);
    rs->canvas_item_set_material(item,material->get_rid());
    rs->canvas_item_set_transform(item,Transform2D(0.0f,Vector2()));
    if(has_tex)rs->canvas_item_add_texture_rect(item,clipped.screen_rect,texture->get_rid(),false,Color(1,1,1,1));
    else rs->canvas_item_add_rect(item,clipped.screen_rect,Color(1,1,1,1));
    return;
}
void draw_rotating_planet_d(MoonFlightApp* app,MoonFlightCanvas* view,const std::string& id,Vec2d center,double radius){
    if(!app->sim||!(radius>0)||!std::isfinite(radius))return;const auto& definition=require_celestial_body(id);double spin=celestial_spin_angle(id,app->sim->time);
    // Keep the system overview cheap: sub-pixel and tiny bodies use the
    // procedural base tint only.  Authored layers are loaded when the body is
    // large enough to show their detail, or when it is the current focus.
    const bool detailed=radius>=6.||id==selected(app);
    const auto viewport=view->get_size();
    // Close ring views can put the entire planet far outside the viewport.
    // Cull its surface before requesting a huge surface/cloud/night LOD.
    const bool surface_detail=detailed&&clip_quad_to_viewport(center,radius/kAuthoredLimbRatio,viewport.x,viewport.y).visible;
    const auto base_id=definition.surface_texture_id.empty()?id:definition.surface_texture_id;
    const auto night_id=definition.night_texture_id;
    const auto cloud_id=definition.cloud_texture_id;
    const auto ring_id=definition.ring_texture_id;
    // The Sun has no authored PNG in the catalog; keep it procedural instead
    // of repeatedly requesting a non-existent sun_8x asset every frame.
    auto texture=surface_detail&&id!="sun"?app->planet_texture(base_id,radius):Ref<Texture2D>();
    auto night=surface_detail&&!night_id.empty()&&id!="sun"?app->planet_texture(night_id,radius):Ref<Texture2D>();
    auto clouds=surface_detail&&!cloud_id.empty()&&id!="sun"?app->planet_texture(cloud_id,radius):Ref<Texture2D>();
    const bool procedural_rings=planetary_rings::supported(id)&&radius>=2.;
    auto rings=!procedural_rings&&detailed&&!ring_id.empty()&&id!="sun"?app->planet_texture(ring_id,radius*2.5):Ref<Texture2D>();
    const auto casters=id!="sun"?shadow_casters(app,app->sim->time):std::vector<ShadowCaster>();
    auto draw_rings=[&]{
        const auto caster=std::find_if(casters.begin(),casters.end(),[&](const ShadowCaster& value){return value.id==id;});
        const double scale=std::min(view->get_size().x,view->get_size().y)/std::max(1e-9,app->span_km);
        if(caster!=casters.end())draw_procedural_ring(app,view,id,center,radius,radius,caster->range*scale,Vec2d{caster->dir.x,-caster->dir.y},.95);
        else draw_procedural_ring(app,view,id,center,radius,0.,0.,{},0.);
    };
    if(id!="sun"){
        view->set_texture_filter(CanvasItem::TEXTURE_FILTER_LINEAR);
        if(procedural_rings)draw_rings();
        else if(rings.is_valid()){
            const auto caster=std::find_if(casters.begin(),casters.end(),[&](const ShadowCaster& value){return value.id==id;});
            const double map_scale=std::min(view->get_size().x,view->get_size().y)/std::max(1e-9,app->span_km);
            if(caster!=casters.end())draw_ring(app,view,id,center,radius,spin,rings,radius,caster->range*map_scale,Vec2d{caster->dir.x,-caster->dir.y},0.95);
            else draw_ring(app,view,id,center,radius,spin,rings,0.,0.,{},0.);
        }else if(id=="saturn"){
            // Keep Saturn's ring silhouette visible at real NASA proportions even if
            // an imported ring texture is unavailable in a development PCK.
            const auto pt=point(center);
            view->draw_arc(pt,float(radius*2.18),0,float(2*PI),128,Color(.82,.72,.55,.72),std::max(1.f,float(radius*.20)),true);
            view->draw_arc(pt,float(radius*1.65),0,float(2*PI),128,Color(.62,.53,.40,.55),std::max(1.f,float(radius*.16)),true);
        }
    }
    const bool atmosphere=definition.atmosphere_strength>0.&&id!="sun";const Color base(float(definition.base_color.r),float(definition.base_color.g),float(definition.base_color.b));const Color atmosphere_tint(float(definition.atmosphere_color.r),float(definition.atmosphere_color.g),float(definition.atmosphere_color.b));
    const auto star_world=position(celestial_root_id(),app->sim->time);
    const double star_radius_km=require_celestial_body(celestial_root_id()).radius_km;
    const auto occluders=collect_occluders(casters,position(id,app->sim->time),id,star_world,star_radius_km);
    draw_program_planet(app,view,id,center,radius,spin,texture,night,clouds,base,occluders);
    // The atmosphere is always the last planet layer.  It must follow the
    // authored surface, cloud and night passes so its translucent veil and
    // attached halo are never hidden by an opaque body draw.
    if(atmosphere){const auto star=body(celestial_root_id(),app->sim->time),body_now=body(id,app->sim->time);const auto sun_vector=Vec2d{star.x-body_now.x,star.y-body_now.y};draw_atmosphere_glow(view,center,radius,std::atan2(-sun_vector.y,sun_vector.x),atmosphere_tint,float(definition.atmosphere_strength),effective_celestial_anim_time(app));}
    // Absolute top-down world: rings stay concentric circles outside the disc.
}
}
void celestial_planet_cleanup(){celestial_planet_cleanup_internal();shared_procedural_ring_shader=Ref<Shader>();saturn_radial_palette=Ref<ImageTexture>();}
void MoonFlightApp::draw_rotating_planet(MoonFlightCanvas* view,const std::string& id,Vector2 center,double radius){
    draw_rotating_planet_d(this,view,id,Vec2d{center.x,center.y},radius);
}
void MoonFlightApp::draw_celestial_map(MoonFlightCanvas* view){
    if(!sim||!sim->player()||!map_view)return;
    set_meta("celestial_forecast_visible",false);set_meta("celestial_forecast_live_conic",false);
    begin_planet_layers(view);
    const auto camera_view=projection(this,view);
    const auto sun=sun_render(this,camera_view);
    if(sun.visible)draw_sun(this,view,sun);
    const auto visible=visible_hierarchy(this,view);const auto chosen=selected(this);std::string hovered;size_t drawn=0,labels=0;
    std::vector<Rect2> occupied;const size_t max_labels=size_t(std::max(1.,camera_view.width*camera_view.height/6500.));
    struct MapLabel{Vector2 position;String text;Color color;};
    std::vector<MapLabel> map_labels;
    for(const auto& id:visible){const auto& d=require_celestial_body(id);if(d.parent.empty())continue;const bool focused=id==chosen||id==map_frame_body();if(d.orbit_radius_km*camera_view.scale()<3.&&!focused)continue;
        // Use the same canonical orbital sampler as the ephemeris code. This
        // keeps the rendered ellipse's focus, eccentricity and periapsis
        // exactly aligned with the body's simulated position.
        const auto parent=position(d.parent,sim->time);auto points=celestial_orbit_points(id,256);
        // Re-anchor the sampled ellipse to the body's current inertial
        // position. This removes any visible phase/origin drift when the map
        // is zoomed while simulation time continues to advance.
        if(!points.empty()){
            const auto actual=position(id,sim->time)-parent;const double actual_angle=std::atan2(actual.y,actual.x);
            size_t nearest=0;double best=INFINITY;for(size_t n=0;n<points.size();++n){const double distance=(points[n]-actual).length();if(distance<best){best=distance;nearest=n;}}
            // Translate the whole sampled path by the residual at the
            // current epoch. The correction is normally sub-pixel; retaining
            // it makes the visible orbit pass exactly through the body's
            // center even while the simulation clock advances.
            const auto correction=actual-points[nearest];for(auto& sample:points)sample=sample+correction;
        }
        if(!bool(get_meta("cinematic_clear_screen",false)))path(view,camera_view,points,parent,id==chosen?Color(.78,.75,.65,.8):Color(.49,.49,.47,.42),id==chosen?1.5f:1.f);
    }
    if(!bool(get_meta("cinematic_clear_screen",false))&&flag(preferences,"showSoi",true))for(const auto& id:visible){const auto& d=require_celestial_body(id);if(!(d.soi_radius_km>0&&std::isfinite(d.soi_radius_km)))continue;const double soi_pixels=d.soi_radius_km*camera_view.scale();if(soi_pixels<18.)continue;circle(view,camera_view,position(id,sim->time),d.soi_radius_km,Color(.42f,.43f,.44f,.55f),1.0f,false);}
    const auto transfer=sim->player()->runtime.find("celestialTransfer");
    if(!bool(get_meta("cinematic_clear_screen",false))&&transfer!=sim->player()->runtime.end()&&transfer->is_object()){
        const auto plan=transfer->find("plan");
        if(plan!=transfer->end()&&plan->is_object()){
            const navigation_display::Frame frame{camera_view,map_frame_body(),sim->time};
            const auto curve=navigation_display::transfer(*plan,frame);PackedVector2Array line;
            const Color ink(.91,.86,.72,.9);auto flush=[&]{if(line.size()>1)view->draw_polyline(line,ink,1.15f,true);line=PackedVector2Array();};
            for(size_t i=1;i<curve.points.size();++i){auto a=curve.points[i-1].screen,b=curve.points[i].screen;
                if(!celestial_map::clip_segment(a,b,camera_view.width,camera_view.height)){flush();continue;}
                if(line.is_empty())line.push_back(point(a));line.push_back(point(b));
            }flush();
            const double required=number(*plan,"departureDvMS")+number(*plan,"intermediateDvMS")+number(*plan,"captureDvMS"),available=number(*plan,"availableDvMS");
            const bool shortfall=required>available;const auto size=view->get_size();const float left=std::max(315.f,size.x*.43f);
            view->draw_string(ui_font,{left,116.f},text_ui(std::string(flag(*plan,"approximation",true)?"转移估算 · ":"转移 · ")+text(*transfer,"phase",text(*transfer,"status","规划"))),HORIZONTAL_ALIGNMENT_LEFT,std::max(100.f,size.x-left-18),12,ink);
            view->draw_string(ui_font,{left,133.f},text_ui(std::string("Δv ")+raw(measure(required,"m/s",1))+" / "+raw(measure(available,"m/s",1))+(shortfall?" · 余量不足":"")),HORIZONTAL_ALIGNMENT_LEFT,std::max(100.f,size.x-left-18),11,shortfall?Color(1,.55,.35):ink);
            set_meta("celestial_transfer_display",text_ui(Json{{"samples",curve.points.size()},{"evaluations",curve.evaluations},{"screenErrorBoundPixels",curve.maximum_visible_error_bound},{"samplingLimited",curve.limited},{"mapReference",frame.reference},{"requiredDvMS",required},{"availableDvMS",available},{"approximation",flag(*plan,"approximation",true)}}.dump()));
        }
    }
    // Soft anti-sunward cones live behind the bodies. Receivers (rings and
    // moons) are darkened by their own shading; drawing the broad cone before
    // them avoids a rectangular overlay cutting across the ring texture.
    // The broad cones are intentionally not composited over the map; the
    // receiver shaders own the visible shadow, so a rectangular overlay can
    // never cut across a ring or moon.
    for(const auto& id:visible){const auto& d=require_celestial_body(id);const auto world=position(id,sim->time),screen=camera_view.project(world);const bool focused=id==chosen||id==map_frame_body();const double physical_radius=d.radius_km*camera_view.scale();
        // Keep physical zoom continuous. The old 42% viewport cap froze Earth
        // at one size while its orbit kept expanding.
        const double draw_radius=celestial_map::planet_draw_radius(physical_radius,camera_view.width,camera_view.height,focused);
        const double radius=draw_radius;
        if(id==celestial_root_id())continue;
        const double cull_radius=body_visual_cull_radius(d,radius);
        if(!camera_view.visible(screen,cull_radius,32.0))continue;const auto at=point(screen);draw_rotating_planet_d(this,view,id,screen,radius);++drawn;
        const bool hover=celestial_pointer_valid&&(Vec2d{celestial_pointer.x,celestial_pointer.y}-screen).length()<=radius+8;
        if(hover)hovered=id;
        if(!camera_view.visible(screen,0,32))continue;
        if(bool(get_meta("cinematic_clear_screen",false)))continue;const auto caption=tr_text(d.name);const auto extent=ui_font->get_string_size(caption,HORIZONTAL_ALIGNMENT_LEFT,-1,12);
        // Center labels; distant bodies fade in, close bodies hide, and hover restores highlight.
        const double label_alpha=std::clamp((24.-radius)/18.,0.,.82);
        if(label_alpha<=0.&&!hover&&id!=chosen)continue;
        Rect2 area(at-Vector2(extent.x*.5+4,extent.y*.5+4),extent+Vector2(8,8));
        bool collision=false;for(const auto& other:occupied)if(area.intersects(other)){collision=true;break;}
        if((!collision&&labels<max_labels)||id==chosen||hover){const float alpha=hover||id==chosen?1.f:float(label_alpha);const Color ink=id==chosen?Color(.97,.93,.83,alpha):hover?Color(.98,.91,.72,alpha):Color(.72,.72,.70,alpha);map_labels.push_back({area.position+Vector2(4,extent.y+5),caption,ink});occupied.push_back(area);++labels;}
    }
    for(const auto& label:map_labels)view->draw_string(ui_font,label.position,label.text,HORIZONTAL_ALIGNMENT_LEFT,-1,12,label.color);
    if(sun.visible){
        draw_sun_flare(this,view,sun,camera_view);
        if(!bool(get_meta("cinematic_clear_screen",false)))draw_sun_label(this,view,sun);
    }
    // The map is intentionally unobstructed: do not draw the large celestial
    // properties panel over the navigation view. Body names and selection
    // rings remain available directly on the map.
    set_meta("celestial_presentation",text_ui(Json{{"hoveredBody",hovered},{"selectedBody",chosen},{"focusedBody",map_frame_body()},{"registryRevision",celestial_catalog_revision()},{"registryBodies",celestial_bodies().size()},{"hierarchyBodies",visible.size()},{"drawnBodies",drawn},{"drawnLabels",labels},{"sunVisible",sun.visible},{"sunCorePixels",sun.core},{"projection","hierarchical-outline"},{"textureSet","reference-spherical-8192-procedural-5x"},{"materialTexturesEnabled",true},{"labelPolicy","center-fade-far-hide-near-hover"},{"soiStyle","gray-solid"},{"spanKm",span_km}}.dump()));
}
void MoonFlightApp::draw_celestial_system(MoonFlightCanvas* view){draw_celestial_map(view);}
void MoonFlightApp::draw_solar_system(MoonFlightCanvas* view){draw_celestial_map(view);}
}



