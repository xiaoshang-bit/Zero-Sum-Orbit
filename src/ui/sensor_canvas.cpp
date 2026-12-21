#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "core/navigation.hpp"
#include "core/collision.hpp"
#include "core/infrared_imaging.hpp"
#include "radar_scope.hpp"
#include "compact_numbers.hpp"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/time.hpp>
#include <map>
#include <optional>
#include <godot_cpp/variant/packed_byte_array.hpp>

using namespace moonflight;
namespace godot {
namespace {
void draw_inactive_corners(MoonFlightCanvas* view,const Rect2& area){
    const auto left=area.position.x+1,top=area.position.y+1;
    const auto right=area.get_end().x-1,bottom=area.get_end().y-1;
    const Color edge(.55,.54,.52,.70);
    for(float x:{left,right})for(float y:{top,bottom}){
        view->draw_line({x,y},{x+(x==left?8.f:-8.f),y},edge);
        view->draw_line({x,y},{x,y+(y==top?8.f:-8.f)},edge);
    }
}
String stext(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
std::string bare(std::string id){if(id.rfind("ship:",0)==0)return id.substr(5);if(id.rfind("missile:",0)==0)return id.substr(8);if(id.rfind("projectile:",0)==0)return id.substr(11);return id;}
struct ThermalTarget {Ship* ship=nullptr;Json* projectile=nullptr;State state;std::string name;bool valid=false;};
// Hold a single frozen exposure while paused. Compare the actual frame
// inputs, including damage/thermal state, rather than guessing which edits
// can change a pixel. The running path never copies the target for caching.
struct FrozenInfrared {
    double time,heading;
    Json detector,status,source,stats;
    FrozenInfrared(double t,const ThermalTarget& target,const Json& lens,const Json& signal)
        :time(t),heading(target.state.theta),detector(lens),status(signal),
         source(target.ship?target.ship->parts:*target.projectile),
         stats(target.ship?target.ship->stats:Json()){}
    bool matches(double t,const ThermalTarget& target,const Json& lens,const Json& signal) const {
        if(time!=t||heading!=target.state.theta||detector!=lens||status!=signal)return false;
        if(target.ship)return stats==target.ship->stats&&source==target.ship->parts;
        return stats.is_null()&&source==*target.projectile;
    }
};
struct SensorCache {
    Ref<Image> infrared_image;
    Ref<ImageTexture> infrared_texture;
    uint64_t last_frame_ms=0;
    std::string image_target,image_owner,image_lens;
    const Simulation* image_world=nullptr;
    uint64_t image_view=0,image_epoch=0,frame_builds=0,paused_hits=0,paused_builds=0;
    double image_time=0.;
    std::optional<FrozenInfrared> frozen;
    int buffer_width=0,buffer_height=0;
    Json radar_hits=Json::array(),infrared_stats=Json::object();
    radar_scope::AutoRange radar_range;
    radar_scope::Frame radar_frame;
    bool dragging=false;
    Vector2 last_pointer;
};
std::map<MoonFlightApp*,SensorCache> caches;
ThermalTarget thermal_target(MoonFlightApp* app,std::string key){ThermalTarget out;auto id=bare(key);if(key.rfind("missile:",0)!=0&&key.rfind("projectile:",0)!=0){if(auto* ship=app->sim->ship(id)){if(!ship->crashed){out.ship=ship;out.state=ship->state;auto contact=known_contact(*app->sim,key);out.name=contact.is_object()?text(contact,"name"):"未知接触";out.valid=true;}return out;}}for(auto& p:app->sim->projectiles)if(text(p,"id")==id&&text(p,"status")!="spent"&&text(p,"status")!="expired"){out.projectile=&p;out.state=state_from_json(p.value("state",p.value("s",Json::object())));out.name=text(p,"name",id);out.valid=true;break;}return out;}
String infrared_reason(MoonFlightApp* app,const std::string& english){static const std::map<std::string,std::string> captions={{"No infrared optical module installed","未安装红外光学模块"},{"No powered infrared camera and radar target","需要正常供电的红外镜头及雷达目标"},{"Infrared lens disabled or failed","红外镜头停用或故障"},{"Infrared control or power unavailable","红外控制或供电不可用"},{"Infrared target occluded by planet","目标被地球或月球遮挡"},{"Lock an enemy or incoming projectile target","请锁定敌方目标或来袭弹体"},{"Target outside infrared mechanical traverse","目标超出红外镜头机械射界"},{"Infrared lens slewing","红外镜头正在转向"},{"Target infrared radiation below detection floor","目标红外辐射低于检测阈值"},{"Infrared image acquired","红外成像在线"}};auto found=captions.find(english);return app->tr_text(found==captions.end()?english:found->second);}
const Json& infrared_detector(MoonFlightApp* app,const Json& status){
    if(auto* own=app->sim->player())for(const auto& p:own->parts)if(text(p,"id")==text(status,"partId"))return app->catalog->definition(p);
    static const Json fallback={{"resolutionPixels",320},{"irBandMinUm",8.},{"irBandMaxUm",14.},{"irApertureDiameterM",.25},{"irNetdK",.12}};return fallback;
}
void make_infrared_frame(MoonFlightApp* app,SensorCache& cache,const ThermalTarget& target,const Json& detector,const Json& status,int width,int height){
    bool resized=cache.infrared_image.is_null()||cache.buffer_width!=width||cache.buffer_height!=height;
    auto started=Time::get_singleton()->get_ticks_usec();
    auto options=infrared_imaging_options(detector,number(status,"distanceKm"),width,height,app->sim->time);options.signal_quality=number(status,"attenuation",1);
    auto frame=target.ship?infrared_ship_frame(*app->catalog,target.ship->parts,target.ship->stats,target.state.theta,options):infrared_projectile_frame(*target.projectile,target.state.theta,options);
    PackedByteArray bytes;bytes.resize(int64_t(frame.rgba.size()));std::copy(frame.rgba.begin(),frame.rgba.end(),bytes.ptrw());
    cache.buffer_width=width;cache.buffer_height=height;cache.infrared_stats=frame.diagnostics;cache.infrared_stats["renderCpuMs"]=(Time::get_singleton()->get_ticks_usec()-started)/1000.;
    cache.infrared_stats["renderWidth"]=width;cache.infrared_stats["renderHeight"]=height;cache.infrared_stats["nativeDetectorResolutionPixels"]=number(detector,"resolutionPixels",320);cache.infrared_stats["renderRasterScale"]=width/std::clamp(number(detector,"resolutionPixels",320),3.,1024.);cache.infrared_stats["softwareRasterLongestSideBudgetPixels"]=1024;
    if(resized)cache.infrared_image=Image::create_from_data(width,height,false,Image::FORMAT_RGBA8,bytes);else cache.infrared_image->set_data(width,height,false,Image::FORMAT_RGBA8,bytes);
    if(resized||cache.infrared_texture.is_null())cache.infrared_texture=ImageTexture::create_from_image(cache.infrared_image);else cache.infrared_texture->update(cache.infrared_image);
}
Rect2 infrared_area(Vector2 size){return {{7,31},{std::max(20.f,size.x-65),std::max(20.f,size.y-70)}};}
std::pair<int,int> infrared_buffer_size(const Json& detector,Rect2 area){
    double width=std::clamp(number(detector,"resolutionPixels",320),3.,1024.);
    double height=std::max(3.,width*area.size.y/area.size.x);
    // Apply the software raster budget uniformly. Clamping each axis
    // separately stretched a large detector's square image in a tall scope.
    double scale=std::min(1.,1024/std::max(width,height));
    return {std::clamp(int(std::round(width*scale)),3,1024),std::clamp(int(std::round(height*scale)),3,1024)};
}
void update_infrared_texture(MoonFlightApp* app,MoonFlightCanvas* view,SensorCache& cache,
                             const ThermalTarget& target,const Json& status,const Rect2& area){
    const auto& lens=infrared_detector(app,status);
    const auto [width,height]=infrared_buffer_size(lens,area);
    const auto& sim=*app->sim;
    const auto key=text(status,"targetId",sim.target_id),lens_id=text(status,"partId");
    const auto now=Time::get_singleton()->get_ticks_msec();
    const bool same=cache.infrared_texture.is_valid()&&cache.image_world==&sim&&
        cache.image_view==view->get_instance_id()&&cache.image_epoch==app->catalog->definition_epoch()&&
        cache.image_target==key&&cache.image_lens==lens_id&&cache.image_owner==sim.player_id&&
        cache.buffer_width==width&&cache.buffer_height==height&&sim.time>=cache.image_time;
    const bool frozen_hit=sim.paused&&same&&cache.frozen&&cache.frozen->matches(sim.time,target,lens,status);
    const bool rebuild=sim.paused?!frozen_hit:(!same||cache.frozen.has_value()||now-cache.last_frame_ms>=100);
    if(frozen_hit)++cache.paused_hits;
    if(rebuild){
        make_infrared_frame(app,cache,target,lens,status,width,height);
        ++cache.frame_builds;
        if(sim.paused){
            cache.frozen.emplace(sim.time,target,lens,status);
            ++cache.paused_builds;
        }else cache.frozen.reset();
        cache.last_frame_ms=now;cache.image_time=sim.time;cache.image_world=&sim;
        cache.image_view=view->get_instance_id();cache.image_epoch=app->catalog->definition_epoch();
        cache.image_lens=lens_id;cache.image_owner=sim.player_id;cache.image_target=key;
        // Full per-surface diagnostics only change on a new exposure.
        const auto stats=stext(cache.infrared_stats.dump());
        view->set_meta("infrared_stats",stats);app->set_meta("infrared_stats",stats);
    }
    const Json record={{"signal",true},{"targetId",key},{"lensId",lens_id},{"paused",sim.paused},
        {"frameBuilds",cache.frame_builds},{"pausedBuilds",cache.paused_builds},{"pausedHits",cache.paused_hits},
        {"frameTimeS",cache.image_time},{"pausedHit",frozen_hit},{"rebuilt",rebuild},
        {"rasterMs",rebuild?number(cache.infrared_stats,"renderCpuMs"):0.}};
    app->set_meta("infrared_frame_stats",stext(record.dump()));
}
double zoom(MoonFlightApp* app){return app->has_meta("sensor_ir_zoom")?std::clamp(double(app->get_meta("sensor_ir_zoom")),1.,8.):1;}
Vector2 pan(MoonFlightApp* app){return app->has_meta("sensor_ir_pan")?Vector2(app->get_meta("sensor_ir_pan")):Vector2();}
void clamp_pan(MoonFlightApp* app,Rect2 area){auto value=pan(app);float x=float(area.size.x*(zoom(app)-1)/2),y=float(area.size.y*(zoom(app)-1)/2);app->set_meta("sensor_ir_pan",Vector2(std::clamp(value.x,-x,x),std::clamp(value.y,-y,y)));}
void zoom_at(MoonFlightApp* app,Rect2 area,double value,Vector2 pointer){double previous=zoom(app),next=std::clamp(value,1.,8.);auto at=pointer-area.get_center();app->set_meta("sensor_ir_pan",at-(at-pan(app))*float(next/previous));app->set_meta("sensor_ir_zoom",next);clamp_pan(app,area);}
void reset_infrared(MoonFlightApp* app){app->set_meta("sensor_ir_zoom",1.);app->set_meta("sensor_ir_pan",Vector2());caches[app].dragging=false;}
}

void clear_sensor_visual_cache(){caches.clear();}

String radar_distance_caption(MoonFlightApp* app,double km){
    if(!std::isfinite(km))return stext("—");
    const std::string base=km<1?"m":"km",unit=app->chosen_unit(base);const double value=app->convert_unit(base=="m"?km*1000:km,base,unit);
    const int digits=value==0?0:std::clamp(int(2-std::floor(std::log10(std::abs(value)))),2,8);
    auto formatted=compact_unit_value(value,unit,digits);const auto space=formatted.find(' ');
    if(space!=std::string::npos)formatted=compact_detail::trim_fraction(formatted.substr(0,space))+formatted.substr(space);
    return stext(formatted);
}

const radar_scope::Frame& radar_scope_frame(MoonFlightApp* app){
    auto& cache=caches[app];auto* own=app&&app->sim?app->sim->player():nullptr;
    if(!own){cache.radar_range={};cache.radar_frame={};return cache.radar_frame;}
    static const Json empty_radar=Json::object();const auto radar_entry=own->runtime.find("radar");
    const auto& radar=radar_entry==own->runtime.end()?empty_radar:*radar_entry;
    // IFF may colour an already measured plot; it supplies no coordinates and
    // never adds a friendly ship or projectile that the radar did not observe.
    std::set<std::string> friendly;
    for(const auto& ship:app->sim->ships)if(ship.faction==own->faction)friendly.insert("ship:"+ship.id);
    for(const auto& p:app->sim->projectiles)if(bare(text(p,"ownerId",text(p,"owner")))==own->id){auto id=text(p,"id");friendly.insert("missile:"+id);friendly.insert("projectile:"+id);}
    cache.radar_frame=radar_scope::update(cache.radar_range,radar,{own->state.x,own->state.y},app->sim->time,own->id,app->sim->target_id,text(own->runtime,"radarLockKey"),radar_observations_available(*own));
    // IFF only changes plot colour. Apply it to the finished visible list,
    // avoiding a deep copy of every measured trajectory and contact record.
    for(auto& contact:cache.radar_frame.visible)if(friendly.count(contact.key))contact.friendly=true;
    return cache.radar_frame;
}
Json radar_scope_diagnostics(MoonFlightApp* app){return radar_scope::diagnostics(radar_scope_frame(app));}
void reset_radar_scope_state(MoonFlightApp* app){auto& cache=caches[app];cache.radar_range={};cache.radar_frame={};cache.radar_hits=Json::array();if(app)app->set_meta("radar_scope_stats",stext(radar_scope::diagnostics(cache.radar_frame).dump()));}

void MoonFlightApp::draw_sensor_scope(MoonFlightCanvas* view,String context){
    // Scopes stay dark in both themes. Only the inset bezel takes the blueprint
    // tint, keeping monochrome readings and radar contact colors unchanged.
    const bool sun=lunar_palette::second_sun();
    const Color bezel=lunar_palette::color(sun?"#153845":lunar_palette::background);
    const Color bezel_ink=lunar_palette::color(sun?"#fffdf5":lunar_palette::text);
    const Color bezel_caption=lunar_palette::color(sun?"#c8dfe3":lunar_palette::muted);
    if(!sim||!catalog||!sim->player())return;auto& cache=caches[this];auto size=view->get_size();view->set_clip_contents(true);view->draw_rect(Rect2({},size),bezel);auto* own=sim->player();
    try{
        if(context=="radar_scope"){
            set_meta("sensor_radar_canvas",view);const auto& frame=radar_scope_frame(this);cache.radar_hits=Json::array();
            auto diagnostics=radar_scope::diagnostics(frame);Json plots=Json::array();
            const auto bounds=radar_scope::layout({size.x,size.y});const float radius=float(bounds.radius);const Vector2 center{float(bounds.center.x),float(bounds.center.y)};
            diagnostics["screen"]={{"centerX",center.x},{"centerY",center.y},{"radius",radius},{"width",size.x},{"height",size.y}};
            if(!frame.online){
                view->set_meta("radar_hit_points",String("[]"));diagnostics["plots"]=plots;set_meta("radar_scope_stats",stext(diagnostics.dump()));
                const Rect2 idle_area({7,31},{std::max(20.f,size.x-14),std::max(20.f,size.y-67)});
                view->draw_rect(idle_area,Color(.008,.008,.008));
                draw_inactive_corners(view,idle_area);
                view->draw_string(ui_font,{10,20},tr_text("雷达离线"),HORIZONTAL_ALIGNMENT_LEFT,size.x-20,13,bezel_ink);view->draw_string(ui_font,size*.5-Vector2(25,-4),"OFFLINE",HORIZONTAL_ALIGNMENT_LEFT,-1,13,bezel_caption);view->draw_string(ui_font,{10,size.y-12},tr_text("探测与轨道解算已关闭"),HORIZONTAL_ALIGNMENT_LEFT,size.x-20,11,bezel_caption);return;
            }
            const Color grid(.22,.37,.31),labels(.58,.71,.64);view->draw_circle(center,radius,Color(.008,.024,.023));
            for(int ring=1;ring<=4;++ring){
                const float r=radius*ring/4;view->draw_arc(center,r,0,float(2*PI),96,grid,ring==4?1.3:1,true);
            }
            view->draw_line(center-Vector2(radius,0),center+Vector2(radius,0),grid);view->draw_line(center-Vector2(0,radius),center+Vector2(0,radius),grid);
            for(int degrees=0;degrees<360;degrees+=10){const double a=degrees*PI/180;const Vector2 axis(float(std::sin(a)),float(-std::cos(a)));const float length=degrees%30==0?6.f:3.f;view->draw_line(center+axis*(radius-length),center+axis*radius,labels,1,true);}
            if(radius>=55)for(const auto& cardinal:std::vector<std::pair<int,Vector2>>{{0,{0,-radius-4}},{90,{radius+3,3}},{180,{0,radius+12}},{270,{-radius-16,3}}})view->draw_string(ui_font,center+cardinal.second-Vector2(cardinal.first==0||cardinal.first==180?8.f:0,0),String::num_int64(cardinal.first),HORIZONTAL_ALIGNMENT_LEFT,24,9,labels);
            view->draw_string(ui_font,{8,14},stext("PPI · 惯性基准"),HORIZONTAL_ALIGNMENT_LEFT,size.x-16,10,Color(.75,.83,.78));
            // +Y is screen-up throughout the scope. The heading marker alone
            // follows the own-ship attitude; no fictitious rotating scan beam.
            const Vector2 heading(float(std::cos(own->state.theta)),float(-std::sin(own->state.theta)));
            view->draw_line(center,center+heading*std::min(18.f,radius*.2f),Color(.78,.92,.83),1,true);
            PackedVector2Array ownship;for(Vec2d p:std::vector<Vec2d>{{6,0},{-4,-3},{-4,3}}){auto q=rotate(p,-own->state.theta);ownship.push_back(center+Vector2(float(q.x),float(q.y)));}ownship.push_back(ownship[0]);view->draw_polyline(ownship,Color(.91,1,.95),1.5f,true);
            const auto picked_key=radar_scope::canonical(raw(String(get_meta("flight_contact_key",String()))));
            for(const auto& contact:frame.visible){
                const auto normalized=radar_scope::project(contact.offset_km,frame.range_km);const Vector2 point=center+Vector2(float(normalized.x*radius),float(normalized.y*radius));
                Color color=contact.kind=="debris"?Color(.62,.62,.62):contact.friendly?Color(.35,.95,.5):contact.enemy?Color(1,.35,.30):Color(.72,.73,.69);
                const float dot=contact.kind=="missile"?3.f:4.f;
                if(contact.kind=="debris")view->draw_rect(Rect2(point-Vector2(dot,dot),Vector2(dot*2,dot*2)),color,false,1.2);
                else if(contact.kind=="missile"){PackedVector2Array triangle;for(Vector2 p:std::vector<Vector2>{{0,-dot},{dot,dot},{-dot,dot}})triangle.push_back(point+p);triangle.push_back(triangle[0]);view->draw_polyline(triangle,color,1.2f,true);}
                else if(contact.enemy){PackedVector2Array diamond;for(Vector2 p:std::vector<Vector2>{{0,-dot},{dot,0},{0,dot},{-dot,0},{0,-dot}})diamond.push_back(point+p);view->draw_polyline(diamond,color,1.4,true);}
                else if(contact.friendly)view->draw_rect(Rect2(point-Vector2(dot,dot),Vector2(dot*2,dot*2)),color,false,1.3);
                else view->draw_circle(point,dot,color,false,1.2,true);
                const bool picked=contact.key==picked_key;
                if(contact.locked){const Color lock(1,.82,.28);for(float x:{-1.f,1.f})for(float y:{-1.f,1.f}){const Vector2 corner=point+Vector2(x*8,y*8);view->draw_line(corner,corner-Vector2(x*4,0),lock,1.6,true);view->draw_line(corner,corner-Vector2(0,y*4),lock,1.6,true);}}
                else if(contact.selected)view->draw_arc(point,8,0,float(2*PI),36,Color(.86,.92,.91),1.2,true);
                if(picked)view->draw_arc(point,11,0,float(2*PI),36,Color(1,1,1),1,true);
                if(radius>=55&&(contact.selected||contact.key==frame.locked_key||picked)){String name=stext(contact.name).left(12)+(contact.locked?stext(" · 锁定"):String());view->draw_string(ui_font,{std::clamp(point.x+13,5.f,std::max(5.f,size.x-128)),std::clamp(point.y-11,29.f,std::max(29.f,size.y-38))},name,HORIZONTAL_ALIGNMENT_LEFT,123,10,color);}
                cache.radar_hits.push_back({{"x",point.x},{"y",point.y},{"key",contact.key},{"name",contact.name}});
                plots.push_back({{"key",contact.key},{"x",point.x},{"y",point.y},{"nx",normalized.x},{"ny",normalized.y},{"distanceKm",contact.distance_km},{"bearingDeg",contact.bearing_deg},{"locked",contact.locked},{"selected",contact.selected},{"friendly",contact.friendly}});
            }
            view->set_meta("radar_hit_points",stext(cache.radar_hits.dump()));diagnostics["plots"]=std::move(plots);set_meta("radar_scope_stats",stext(diagnostics.dump()));
            view->draw_string(ui_font,{9,size.y-(size.y<180?6:20)},stext(frame.locked_key.empty()?"自动总览 · 量程 ":"自动跟踪 · 量程 ")+radar_distance_caption(this,frame.range_km),HORIZONTAL_ALIGNMENT_LEFT,size.x-18,11,Color(.78,.84,.80));
            String footer=stext("圈距 ")+radar_distance_caption(this,frame.ring_step_km)+stext(" · 圈外 ")+String::num_int64(frame.outside_count);
            if(frame.stale_count)footer+=stext(" · 旧接触 ")+String::num_int64(frame.stale_count);
            if(size.y>=180)view->draw_string(ui_font,{9,size.y-6},footer,HORIZONTAL_ALIGNMENT_LEFT,size.x-18,10,Color(.59,.69,.64));return;
        }
        if(context!="infrared_scope")return;set_meta("sensor_infrared_canvas",view);const auto status=own->runtime.value("infrared",Json::object());auto area=infrared_area(size);
        const auto target=flag(status,"signal")?thermal_target(this,text(status,"targetId",sim->target_id)):ThermalTarget{};
        const bool signal=target.valid;
        auto reason=infrared_reason(this,text(status,"reason","No infrared optical module installed"));view->draw_rect(area,Color(.008,.008,.008));view->draw_string(ui_font,{10,20},reason,HORIZONTAL_ALIGNMENT_LEFT,size.x-20,12,bezel_ink);
        if(signal){
            update_infrared_texture(this,view,cache,target,status,area);
            // Pan and digital zoom always use the current pointer state.
            clamp_pan(this,area);auto z=zoom(this);Vector2 image_size=area.size*float(z),image_origin=area.get_center()-image_size*.5+pan(this);view->set_texture_filter(CanvasItem::TEXTURE_FILTER_LINEAR);view->draw_texture_rect(cache.infrared_texture,Rect2(image_origin,image_size),false);
            Vector2 center=area.get_center();for(float sign:{-1.f,1.f}){view->draw_line(center+Vector2(sign*8,0),center+Vector2(sign*17,0),Color(.55,.55,.55));view->draw_line(center+Vector2(0,sign*8),center+Vector2(0,sign*17),Color(.55,.55,.55));}
        }else{
            cache.frozen.reset();cache.image_world=nullptr;
            if(has_meta("infrared_stats"))remove_meta("infrared_stats");
            if(view->has_meta("infrared_stats"))view->remove_meta("infrared_stats");
            const Json record={{"signal",false},{"paused",sim->paused},{"pausedHit",false},{"rebuilt",false},
                {"frameBuilds",cache.frame_builds},{"pausedBuilds",cache.paused_builds},{"pausedHits",cache.paused_hits}};
            set_meta("infrared_frame_stats",stext(record.dump()));
            draw_inactive_corners(view,area);view->draw_string(ui_font,area.get_center()-Vector2(36,-4),"NO SIGNAL",HORIZONTAL_ALIGNMENT_LEFT,-1,13,bezel_caption);
        }
        // Keep zoomed imagery inside the image area. A single quiet status line
        // replaces the old zoom buttons and duplicated operation instructions.
        view->draw_rect(Rect2({0,0},{size.x,31}),bezel);view->draw_string(ui_font,{10,20},signal?stext(target.name).left(18):reason,HORIZONTAL_ALIGNMENT_LEFT,size.x-20,12,bezel_ink);
        view->draw_rect(Rect2({0,size.y-36},{size.x,36}),bezel);
        if(signal){
            view->draw_rect(Rect2({size.x-57,31},{57,std::max(0.f,size.y-67)}),bezel);
            const auto& metrics=cache.infrared_stats;float bar_x=size.x-52,top=area.position.y+19,bottom=area.position.y+area.size.y-5,bar_h=std::max(12.f,bottom-top);
            for(int i=0;i<32;++i){float value=1-i/31.f;view->draw_rect(Rect2({bar_x,top+bar_h*i/32},{7,bar_h/32+1}),Color(value,value,value));}
            view->draw_string(ui_font,{bar_x-1,area.position.y+10},tr_text("亮温 K"),HORIZONTAL_ALIGNMENT_LEFT,51,9,bezel_caption);
            for(const auto& tick:std::vector<std::pair<float,double>>{{top,number(metrics,"brightnessHighK")},{top+bar_h*.5f,number(metrics,"brightnessMidK")},{bottom,number(metrics,"brightnessLowK")}})view->draw_string(ui_font,{bar_x+10,tick.first+3},String::num(tick.second,0),HORIZONTAL_ALIGNMENT_LEFT,40,9,bezel_caption);
            view->draw_string(ui_font,{10,size.y-22},String::num(number(metrics,"bandMinUm",8),0)+"-"+String::num(number(metrics,"bandMaxUm",14),0)+stext(" µm · ")+tr_text("自动亮温 · 白热"),HORIZONTAL_ALIGNMENT_LEFT,size.x-20,10,bezel_caption);
            view->draw_string(ui_font,{10,size.y-8},unit_value(number(status,"distanceKm"),"km",2)+stext(" · ")+tr_text("有效采样")+" "+String::num(number(metrics,"effectiveSamples"),1)+" px",HORIZONTAL_ALIGNMENT_LEFT,size.x-20,10,bezel_caption);
        }

    }catch(const std::exception& e){view->draw_string(ui_font,{10,34},stext(e.what()),HORIZONTAL_ALIGNMENT_LEFT,size.x-20,11,Color(1,.5,.4));}
}

void MoonFlightApp::sensor_scope_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event){if(!sim||!sim->player())return;auto& cache=caches[this];try{
    Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;Ref<InputEventKey> key=event;
    if(context=="radar_scope"){
        const auto& frame=radar_scope_frame(this);if(!frame.online){view->set_meta("radar_hit_points",String("[]"));close_contact_menu();return;}
        if(button.is_valid()&&button->is_pressed()&&button->get_button_index()==MOUSE_BUTTON_LEFT){
            close_contact_menu();const auto bounds=radar_scope::layout({view->get_size().x,view->get_size().y});const Vector2 center(float(bounds.center.x),float(bounds.center.y));double best=14;std::string picked;
            if(button->get_position().distance_to(center)<=bounds.radius)for(const auto& contact:frame.visible){const auto q=radar_scope::project(contact.offset_km,frame.range_km);const Vector2 point=center+Vector2(float(q.x*bounds.radius),float(q.y*bounds.radius));double distance=point.distance_to(button->get_position());if(distance<best){picked=contact.key;best=distance;}}
            if(!picked.empty()){show_contact_menu(stext(picked),view->get_global_position()+button->get_position(),view);view->queue_redraw();view->grab_focus();view->accept_event();}
        }return;
    }
    if(context!="infrared_scope")return;auto size=view->get_size();auto area=infrared_area(size);
    if(key.is_valid()&&key->is_pressed()&&!key->is_echo()){auto code=key->get_keycode();if(code==KEY_0||code==KEY_HOME){reset_infrared(this);view->queue_redraw();view->accept_event();return;}}
    if(button.is_valid()){
        auto index=button->get_button_index();auto pointer=button->get_position();if(button->is_pressed()&&(index==MOUSE_BUTTON_WHEEL_UP||index==MOUSE_BUTTON_WHEEL_DOWN)){zoom_at(this,area,zoom(this)*(index==MOUSE_BUTTON_WHEEL_UP?1.25:1/1.25),pointer);view->queue_redraw();view->accept_event();return;}
        if(index==MOUSE_BUTTON_RIGHT&&button->is_pressed()){reset_infrared(this);view->queue_redraw();view->accept_event();return;}
        if(index==MOUSE_BUTTON_LEFT){view->grab_focus();if(button->is_pressed()){if(button->is_double_click())reset_infrared(this);else if(area.has_point(pointer)){cache.dragging=true;cache.last_pointer=pointer;}}else cache.dragging=false;view->queue_redraw();view->accept_event();}
    }else if(motion.is_valid()&&cache.dragging){auto pointer=motion->get_position();set_meta("sensor_ir_pan",pan(this)+pointer-cache.last_pointer);cache.last_pointer=pointer;clamp_pan(this,area);view->queue_redraw();view->accept_event();}
}catch(const std::exception& e){cache.dragging=false;show_message(stext(e.what()));}}
}
