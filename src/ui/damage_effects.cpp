#include "godot/app.hpp"
#include "core/saddle_geometry.hpp"
#include "core/damage_effects.hpp"
#include "core/pressure_opening.hpp"
#include "surface_sunlight.hpp"
#include "core/debris.hpp"
#include "core/presentation.hpp"
#include "core/panels.hpp"
#include "core/weapon_thermal.hpp"
#include "core/ciws_geometry.hpp"
#include "core/laser_geometry.hpp"
#include "core/battery_geometry.hpp"
#include "part_view.hpp"
#include "impact_effect_visuals.hpp"
#include "flight_optical_scene.hpp"
#include "fragment_key_cache.hpp"
#include "fragment_visual_variation.hpp"
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <algorithm>
#include <map>
#include <limits>
#include <tuple>
using namespace moonflight;
namespace godot {
namespace {
constexpr int glow_limit=144,source_limit=192,detailed_fragment_limit=32;
float fragment_visual_opacity(const Simulation* simulation,const Json& piece){
    if(simulation&&debris_retains_inventory(*simulation,piece))return 1;
    return float(std::clamp((debris_lifetime_s(piece)-number(piece,"age"))/.35,0.,1.));
}
double random(uint32_t seed){seed^=seed>>16;seed*=0x7feb352du;seed^=seed>>15;seed*=0x846ca68bu;seed^=seed>>16;return double(seed)/4294967296.;}
uint32_t hash(const std::string& id){uint32_t n=2166136261u;for(unsigned char c:id)n=(n^c)*16777619u;return n;}
bool onscreen(MoonFlightCanvas* v,Vector2 p,float margin=160){auto s=v->get_size();return std::isfinite(p.x)&&std::isfinite(p.y)&&p.x>-margin&&p.y>-margin&&p.x<s.x+margin&&p.y<s.y+margin;}
void count(MoonFlightCanvas* v,const char* kind,int amount=1){v->effect_counts[kind]=number(v->effect_counts,kind)+amount;}
int particle_limit(MoonFlightCanvas* v){
    if(!v->effect_counts.contains("particleBudget")){auto quality=v->app?text(v->app->preferences,"materialDetail","high"):"high";v->effect_counts["particleBudget"]=quality=="low"?256:quality=="standard"?512:quality=="ultra"?1024:768;v->effect_counts["glowBudget"]=glow_limit;v->effect_counts["effectSourceBudget"]=source_limit;v->effect_counts["detailedFragmentBudget"]=detailed_fragment_limit;}
    return int(number(v->effect_counts,"particleBudget",768));
}
int remaining(MoonFlightCanvas* v){return std::max(0,particle_limit(v)-v->effect_particle_count);}
bool source_room(MoonFlightCanvas* v){particle_limit(v);if(number(v->effect_counts,"effectSources")>=source_limit){count(v,"effectSourceBudgetDropped");return false;}count(v,"effectSources");return true;}
bool reserve_particle(MoonFlightCanvas* v,Vector2 at,float margin=50){if(!onscreen(v,at,margin)){count(v,"culledParticles");return false;}if(remaining(v)<=0){count(v,"particleBudgetDropped");return false;}++v->effect_particle_count;v->effect_counts["activeParticles"]=v->effect_particle_count;return true;}
// All sparks, vapor puffs and soft halos share plain, untagged canvas meshes.
// No per-particle Node, light, physics body or draw command is created.
struct EffectBatch {
    MoonFlightCanvas* view;std::vector<Vector3> vertices;std::vector<Color> colors;bool upload=true;size_t peak_vertices=0,generated_vertices=0;
    explicit EffectBatch(MoonFlightCanvas* v,bool render=true):view(v),upload(render){}
    ~EffectBatch(){submit();}
    void submit(){if(vertices.empty())return;if(!upload){count(view,"effectDryRunSubmissions");vertices.clear();colors.clear();return;}PackedVector3Array packed_vertices;PackedColorArray packed_colors;packed_vertices.resize(vertices.size());packed_colors.resize(colors.size());std::copy(vertices.begin(),vertices.end(),packed_vertices.ptrw());std::copy(colors.begin(),colors.end(),packed_colors.ptrw());Ref<ArrayMesh> mesh;mesh.instantiate();Array a;a.resize(Mesh::ARRAY_MAX);a[Mesh::ARRAY_VERTEX]=packed_vertices;a[Mesh::ARRAY_COLOR]=packed_colors;mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,a);view->effect_meshes.push_back(mesh);view->draw_mesh(mesh,Ref<Texture2D>());count(view,"effectMeshSubmissions");vertices.clear();colors.clear();}
    void triangle(Vector2 a,Vector2 b,Vector2 c,Color ca,Color cb,Color cc){for(auto p:{a,b,c})if(!std::isfinite(p.x)||!std::isfinite(p.y)){count(view,"invalidEffectGeometryDropped");return;}for(auto color:{ca,cb,cc})if(!std::isfinite(color.r)||!std::isfinite(color.g)||!std::isfinite(color.b)||!std::isfinite(color.a)){count(view,"invalidEffectGeometryDropped");return;}if(vertices.size()+3>60000)submit();for(auto p:{a,b,c})vertices.push_back({p.x,p.y,0});colors.push_back(ca);colors.push_back(cb);colors.push_back(cc);generated_vertices+=3;peak_vertices=std::max(peak_vertices,vertices.size());}
    void quad(Vector2 a,Vector2 b,Vector2 c,Vector2 d,Color ca,Color cb,Color cc,Color cd){triangle(a,b,c,ca,cb,cc);triangle(a,c,d,ca,cc,cd);}
    void radial(Vector2 at,float radius,Color color,bool halo=false){
        const int segments=16;const float radii[]={0,.12f,.34f,.66f,1},alphas[]={.94f,.72f,.25f,.055f,0};int rings=halo?4:1;
        for(int ring=0;ring<rings;++ring){float r0=halo?radii[ring]*radius:0,r1=halo?radii[ring+1]*radius:radius;Color inner=color,outer=color;inner.a*=halo?alphas[ring]:1;outer.a*=halo?alphas[ring+1]:0;
            for(int i=0;i<segments;++i){double a=2*PI*i/segments,b=2*PI*(i+1)/segments;Vector2 da(float(std::cos(a)),float(std::sin(a))),db(float(std::cos(b)),float(std::sin(b)));if(r0==0)triangle(at,at+da*r1,at+db*r1,inner,outer,outer);else quad(at+da*r0,at+da*r1,at+db*r1,at+db*r0,inner,outer,outer,inner);}}
    }
};
bool glow(EffectBatch& batch,Vector2 at,float radius,Color color){auto* v=batch.view;if(color.a<1.f/2048||radius<.4||!std::isfinite(radius)||!onscreen(v,at,radius))return false;particle_limit(v);if(number(v->effect_counts,"glowMeshes")>=glow_limit){count(v,"glowBudgetDropped");return false;}batch.radial(at,std::min(radius,320.f),color,true);count(v,"glowMeshes");return true;}
bool spark(EffectBatch& batch,Vector2 at,Vector2 velocity,float width,Color color,const char* kind){auto* v=batch.view;if(color.a<.002||!reserve_particle(v,at))return false;count(v,kind);float length=velocity.length();Vector2 dir=length>.001?velocity/length:Vector2(1,0),side(-dir.y,dir.x),tail=at-dir*std::clamp(length,.8f,18.f);float half=std::clamp(width*.5f,.35f,1.7f);Color fade=color,transparent=color;fade.a*=.15f;transparent.a=0;batch.quad(tail-side*half,at-side*half,at+side*half,tail+side*half,fade,color,color,fade);batch.quad(tail-side*(half+.7f),at-side*(half+.7f),at-side*half,tail-side*half,transparent,transparent,color,fade);batch.quad(tail+side*half,at+side*half,at+side*(half+.7f),tail+side*(half+.7f),fade,color,transparent,transparent);return true;}
// A small spherical fleck cools by radiation in vacuum. This is presentation
// cooling of already hot ejecta; it neither heats the target nor adds damage.
double fleck_temperature(double initial,double radius,double age){constexpr double sigma=5.670374419e-8;double loss=9*.7*sigma*std::max(0.,age)/(2700*std::max(.00004,radius)*650);return std::max(285.,std::pow(std::pow(std::max(285.,initial),-3)+loss,-1./3));}
#include "impact_effect_visuals.inc"
struct CachedEjecta {ImpactEjecta cloud;uint64_t used=0;double max_speed=0,max_offset=0;};
std::map<std::string,CachedEjecta> ejecta_cache;uint64_t ejecta_serial=0;
const CachedEjecta& ejecta_for(const Json& site,uint32_t seed){
    Json input=Json::object();for(auto field:{"x","y","kind","face","radiusM","incidentJ","energyJ","residualJ","visualEjectaEnergyJ","effectiveEjectaMassKg","temperatureK","normalLocal","relativeVelocityLocalMS","exitPositionM","penetrated","timeS"})if(site.contains(field))input[field]=site[field];std::string key=std::to_string(seed)+input.dump();auto found=ejecta_cache.find(key);if(found!=ejecta_cache.end()){found->second.used=++ejecta_serial;return found->second;}
    if(ejecta_cache.size()>=256){auto oldest=std::min_element(ejecta_cache.begin(),ejecta_cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});ejecta_cache.erase(oldest);}CachedEjecta cached;cached.cloud=impact_ejecta_particles(site,seed,32);cached.used=++ejecta_serial;Vec2d origin{number(site,"x"),number(site,"y")};for(auto& p:cached.cloud.particles){if(text(site,"kind")=="projectile-powder")p.lifetime_s=std::min(p.lifetime_s,.35);else if(text(site,"kind")=="projectile-fragment")p.lifetime_s=std::min(p.lifetime_s,.45);cached.max_speed=std::max(cached.max_speed,p.ejection_ms.length());cached.max_offset=std::max(cached.max_offset,(p.local_position_m-origin).length());}return ejecta_cache.emplace(std::move(key),std::move(cached)).first->second;
}
void impact_cloud(EffectBatch& batch,const Json& raw,State current,double time,double scale,uint32_t seed,const std::function<Vector2(State)>& project,const char* counter,const ImpactMaterial& material=ImpactMaterial{}){
    auto* view=batch.view;double age=time-number(raw,"timeS",-100),incident=number(raw,"incidentJ",number(raw,"energyJ"));if(!std::isfinite(time)||!std::isfinite(scale)||!std::isfinite(age)||!std::isfinite(incident)||scale<=0||age<0||age>1.8||incident<=0||text(raw,"kind")=="laser")return;if(remaining(view)<=0){count(view,"particleBudgetDropped");return;}
    Json legacy;const Json* source=&raw;if(!raw.contains("birthState")){if(age>.55)return;current.x-=current.vx*age;current.y-=current.vy*age;current.theta-=current.omega*age;current.t=time-age;legacy=raw;legacy["birthState"]=state_to_json(current);source=&legacy;}const auto& site=*source;
    const auto& cached=ejecta_for(site,seed);const auto& cloud=cached.cloud;if(cloud.particles.empty())return;ImpactEjectaParticle light;light.local_position_m={number(site,"x"),number(site,"y")};auto anchor=project(impact_ejecta_state(site,light,time));auto birth=site.value("birthState",Json::object());double envelope=(cached.max_offset+(cached.max_speed+std::abs(number(birth,"omega"))*std::hypot(light.local_position_m.x,light.local_position_m.y))*age)*scale+16;
    if(!onscreen(view,anchor,float(std::min(envelope,1e7)))){count(view,"culledImpactClouds");return;}
    if(!source_room(view))return;
    const bool high_energy=incident>=1e5;
    int amount=high_energy?(scale<.4?6:scale<2?14:scale<8?20:scale<24?26:32):(scale<2?4:scale<8?10:scale<24?18:32);amount=std::min(amount,int(cloud.particles.size()));if(amount<int(cloud.particles.size()))count(view,"mergedParticleClouds");ThermalEmission brightest;
    count(view,material.kind==ImpactChipKind::metal?"metalImpactSources":material.kind==ImpactChipKind::brittle?"brittleImpactSources":"compositeImpactSources");
    for(int n=0;n<amount&&remaining(view)>0;++n){const auto ordinal=size_t(n)*cloud.particles.size()/amount;const auto& particle=cloud.particles[ordinal];if(age>=particle.lifetime_s)continue;auto state=impact_ejecta_state(site,particle,time);auto at=project(state);Vec2d relative{(state.vx-current.vx)*1000,(state.vy-current.vy)*1000};auto visual=impact_fleck_visual(particle,material,age,scale,{float(relative.x*scale),float(-relative.y*scale)},seed^uint32_t(ordinal)*747796405u);if(visual.emission.intensity>brightest.intensity)brightest=visual.emission;if(draw_impact_fleck(batch,at,visual,counter))count(view,particle.backface?"backfaceEjecta":"frontfaceEjecta");}
    if(view->context!="flight"||!site.contains("depositedEnergyJ"))draw_impact_flash(batch,anchor,impact_flash_visual(site,cloud.energy_budget_j,age,scale,brightest));
}
Json projectile_breakup_site(const Json& event){
    const double deposited=std::max(0.,number(event,"depositedEnergyJ",number(event,"opticalEnergyScaleJ"))),mass=std::max(1e-9,number(event,"projectileMassKg",.001));
    const double dust_mass=std::clamp(mass*.02,1e-9,.05);
    const auto position=event.value("position",Json::object()),velocity=event.value("targetSurfaceVelocityMS",event.value("targetVelocityMS",Json::object()));
    State birth{number(position,"x"),number(position,"y"),number(velocity,"x")/1000,number(velocity,"y")/1000,0,0,number(event,"time")};
    // These grains are only a short optical representation of deposited work.
    // Hazardous residual kinetic energy remains exclusively in core packets.
    return {{"kind",flag(event,"projectilePowdered")?"projectile-powder":"projectile-fragment"},{"timeS",birth.t},{"x",0.},{"y",0.},{"radiusM",std::max(.0001,number(event,"diameterM",.01)*.5)},{"incidentJ",deposited},{"visualEjectaEnergyJ",std::min(deposited*.002,.5*dust_mass*120.*120.)},{"effectiveEjectaMassKg",dust_mass},{"temperatureK",std::clamp(285.+deposited*.005/(mass*500.),285.,2400.)},{"normalLocal",event.value("normal",Json{{"x",1.},{"y",0.}})},{"relativeVelocityLocalMS",event.value("incomingRelativeVelocityMS",Json::object())},{"birthState",state_to_json(birth)}};
}
void projectile_breakup_cloud(EffectBatch& batch,const Json& event,Vector2 center,double scale,Vec2d base,double time){
    const auto type=text(event,"type");
    const bool high_energy_strike=(type=="projectile-intercept"&&number(event,"opticalEnergyScaleJ")>100.)||(type=="kinetic-contact"&&number(event,"depositedEnergyJ")>=5e4);
    const double age=time-number(event,"time",-100),life=flag(event,"projectilePowdered")?.35:high_energy_strike?.65:.45;
    if(age<0||age>=life||(!flag(event,"projectilePowdered")&&!flag(event,"projectileFragmented")&&!high_energy_strike))return;
    const auto site=projectile_breakup_site(event);auto birth=state_from_json(site.at("birthState"));
    auto project=[&](State state){return center+Vector2(float((state.x-base.x)*1000*scale),float(-(state.y-base.y)*1000*scale));};
    impact_cloud(batch,site,birth,time,scale,hash(text(event,"projectileId"))^uint32_t(std::max(0.,birth.t)*1000003),project,"projectileDustParticles",impact_material_family("steel"));
}
// A contact can outlive both its projectile and the struck part. Draw its
// brief surface flash from the deposited work and pre-impact surface velocity.
// No collision packet or additional energy is introduced into the simulation.
bool draw_kinetic_light(EffectBatch& batch,double energy,Vec2d n,Vector2 at,double age,double scale){
    if(!std::isfinite(energy)||energy<=0||scale<=0||age<0)return false;
    const double strength=std::clamp(std::log1p(energy/100.)/12.,0.,1.);
    const double mega=std::clamp(std::log1p(std::max(0.,energy-2e5)/1e6)/6.,0.,1.);
    const double life=.035+.085*strength+.16*mega;
    if(age>=life||strength<.002)return false;
    const double length=n.length();
    if(!std::isfinite(length)||length<=1e-10)return false;
    const float phase=float(age/life);
    ImpactFlashVisual flash;
    flash.visible=true;flash.tangent={float(-n.y/length),float(-n.x/length)};
    flash.along=float(std::clamp((.012+std::sqrt(energy)*.00006)*scale+6.*strength+18.*mega,2.,26.+54.*mega));
    flash.across=std::max(1.2f,flash.along*float(.32+.22*mega));
    flash.color=Color(1.f,.91f-.55f*phase,.72f-.60f*phase,float(strength)*(1.f-phase)*(1.f-phase));
    if(!draw_impact_flash(batch,at,flash))return false;
    if(mega>.05){
        const float core_fade=(1.f-phase)*(1.f-phase);
        glow(batch,at,std::max(7.f,flash.across*1.3f),Color(1.f,.96f-.28f*phase,.86f-.48f*phase,float(.85*mega)*core_fade));
        // Brief optical diffraction spike along impact normal for high-energy KKV/explosion flashes.
        if(phase<.55f){
            ImpactFlashVisual cross_flare;
            cross_flare.visible=true;
            cross_flare.tangent=Vector2(-flash.tangent.y,flash.tangent.x);
            cross_flare.along=flash.along*float(.62+.25*mega);
            cross_flare.across=std::max(1.2f,flash.across*.26f);
            cross_flare.color=Color(1.f,.95f-.35f*phase,.82f-.55f*phase,float(.55*mega)*(1.f-phase/.55f));
            draw_impact_flash(batch,at,cross_flare);
        }
    }
    count(batch.view,"recordedContactFlashes");return true;
}
bool draw_kinetic_contact_flash(EffectBatch& batch,const Json& event,Vector2 at,double age,double scale){
    const auto normal=event.find("normal");if(normal==event.end())return false;
    return draw_kinetic_light(batch,number(event,"depositedEnergyJ",number(event,"opticalEnergyScaleJ")),{number(*normal,"x"),number(*normal,"y")},at,age,scale);
}
struct LaserContact {Json beam;double first=0,last=0;std::deque<Json> samples;};
struct LaserHistory {std::map<std::string,LaserContact> contacts;double time=-1;uint64_t used=0;};
std::map<uint64_t,LaserHistory> laser_history;uint64_t laser_serial=0;
// Positions and aperture are in metres until the final projection. The
// handed tangent also mirrors the *pattern*, including rotating fragments.
struct ShellOutlet {
    Vector2 origin,out,side;
    double scale,radius,age;
    uint32_t seed;
    Vector2 arm; // screen-space offset from the moving centre of mass
    // Evaluate each particle at its launch angle. With constant ship velocity
    // the common translation cancels, but the outlet carries tangential speed.
    Vector2 point(double axial,double lateral,double dt,double omega)const{
        const auto delta=(out*float(axial)+side*float(lateral))*float(scale);
        if(std::abs(omega*dt)<1.e-7)return origin+delta;
        const auto travel=Vector2(arm.y,-arm.x)*float(omega*dt);
        return origin+(arm+travel+delta).rotated(float(omega*dt))-arm;
    }
};

// A folded strip of torn sheet with two differently lit faces and a narrow
// bright cut edge. No added glow, collision object or independent draw call.
void shell_chip(EffectBatch& batch,const ShellOutlet& b,Vector2 p,double age,double size,
                double fade,uint32_t seed){
    const double spin=2.*PI*random(seed+11)+age*(random(seed+12)-.5)*36.;
    const double tilt=2.*PI*random(seed+13)+age*(random(seed+14)-.5)*27.;
    const double projection=std::abs(std::cos(tilt));
    const double glint=std::pow(std::abs(std::sin(tilt+spin*.4)),14.);
    const float half=float(std::clamp(size*b.scale,.62,6.8));
    const float width=std::max(.46f,half*float((.2+.42*random(seed+15))*(.24+.76*projection)));
    const auto u=b.out*float(std::cos(spin))+b.side*float(std::sin(spin));
    const auto v=b.side*float(std::cos(spin))-b.out*float(std::sin(spin));
    const float alpha=float(fade*(.76+.24*random(seed+16)));
    const float light=float(.29+.34*random(seed+17)+.34*glint);
    const Color face(light*.96f,light,light*1.02f,alpha);
    const Color dark(light*.31f,light*.36f,light*.4f,alpha);
    const Color edge(.76+.24*glint,.8+.2*glint,.84+.16*glint,alpha);
    if(half<1.4f){
        batch.quad(p-u*half,p-v*width-u*(half*.45f),p+u*half,p+v*width,face,edge,face,dark);
        return;
    }
    const auto left=p-u*half+v*(width*.13f),right=p+u*half-v*(width*.16f);
    const auto bevel=v*std::min(.67f,width*.48f);
    const auto a=p-u*(half*float(.52+.39*random(seed+18)))-v*width;
    const auto c=p+u*(half*float(.12+.75*random(seed+19)))-v*(width*.63f);
    batch.quad(left,a,c,right,face,dark,face,edge);
    batch.quad(left,right,p+u*(half*.57f)+v*width,p-u*(half*.82f)+v*(width*.55f),dark,face,dark,face);
    batch.quad(a,c,c+bevel,a+bevel,edge,edge,face,dark);
}

void shell_spall(EffectBatch& batch,const ShellOutlet& b,int samples,double omega){
    if(b.age>=2.1)return;
    int strips=0,fines=0;
    for(int i=0;i<samples&&remaining(batch.view)>0;++i){
        const uint32_t k=b.seed+uint32_t(i)*747796405u;
        const double t=b.age-.085*random(k+1);
        const double grain=std::pow(random(k+2),3.);
        const double life=.48+.77*random(k+3)+.85*grain;
        if(t<0.||t>=life)continue;
        const double a=2.*PI*random(k+4);
        const double rim=b.radius*(.69+.57*random(k+5));
        // Large folded pieces coast more slowly than the fine spall.
        const double speed=(7.+39.*random(k+6))/(1.+1.9*grain);
        const double scatter=a+(random(k+7)-.5)*.88;
        const double x=std::cos(a)*rim+t*speed*(.51+std::cos(scatter));
        const double y=std::sin(a)*rim+t*speed*std::sin(scatter);
        const auto pt=b.point(x,y,t,omega);
        if(!reserve_particle(batch.view,pt))continue;
        const double size=(.023+.28*grain)*std::clamp(std::sqrt(b.radius/6.),.22,1.24);
        const double fade=std::min(1.,(1.-t/life)*2.);
        shell_chip(batch,b,pt,t,size,fade,k);
        if(size*b.scale>=1.4)++strips;else ++fines;
    }
    if(strips)count(batch.view,"shellMetalFragments",strips);
    if(fines)count(batch.view,"shellFineFragments",fines);
}

// Optical proxy for unresolved droplets. Only the liquid supply scatters
// light. Expanding gas broadens the fan but does not paint a white cloud.
// The cross section fades with dilution and is sampled in metres. A fixed
// exposure and angular distribution are artistic choices, not fluid inputs.
void vacuum_spray(EffectBatch& batch,const ShellOutlet& b,double speed,double liquid,
                  double vapor,bool cold,double sunlight,double omega,bool torn=false){
    if(!(liquid>1.e-8&&speed>0.&&b.scale>0.&&b.age>0.)||remaining(batch.view)<=0)return;
    const double gas=vapor/(liquid+vapor);
    const double radius=std::max(.0001,b.radius);
    const double lit=.12+.88*sunlight;
    const double load=std::sqrt(liquid/(liquid+.48));
    const double spread=(cold?.188:.062)+.35*std::sqrt(gas)+(torn?.19:0.);
    // A broad release has a long, optically thick near field. Truncate
    // brightness at a finite residence time, never past the moving front.
    const double visible=torn?std::min(speed*1.9,4.8*radius+speed*.30):std::clamp(speed*.157+5.8*std::sqrt(radius),.32,40.);
    const double reach=std::min(speed*b.age,visible);
    if(reach*b.scale<.6)return;
    auto* view=batch.view;
    const double span=reach*b.scale;
    // Only unresolved liquid close to the opening contributes a faint veil.
    // Angular bins are symmetric and fixed in the emission frame. No spatial
    // phase, crosswind or drifting noise field in a stationary vacuum jet.
    const double optical=lit*load*(torn?.145:cold?.18:.095);
    if(optical>.001&&reserve_particle(view,b.origin,float(span+radius*b.scale))){
        const int steps=span>85.?24:12;
        constexpr int bands=16;
        Vector2 previous[bands+1];Color shade[bands+1];
        for(int i=0;i<=steps;++i){
            const double s=double(i)/steps,u=s*s,x=reach*u;
            const double width=radius+spread*x;
            const double half=std::max(width,.65/b.scale);
            const double density=optical*(1.-u)*(1.-u)*(radius+.016)/(width+.016)
                                 *std::min(1.,width*b.scale+.16);
            Vector2 left;Color left_tint;
            Vector2 prior_left;Color prior_tint;
            for(int j=0;j<=bands;++j){
                const double y=2.*j/bands-1.;
                const auto p=b.point(x,half*y,x/speed,omega);
                const double radial=std::max(0.,1.-y*y);
                const double scatter=radial*radial*std::exp(-(torn?.65:2.5)*y*y);
                const Color tint(.81,.88,.96,float(density*scatter));
                if(i&&j)batch.quad(prior_left,previous[j],p,left,prior_tint,shade[j],tint,left_tint);
                if(i){prior_left=previous[j];prior_tint=shade[j];}
                left=previous[j]=p;left_tint=shade[j]=tint;
            }
        }
        count(view,"jetScatteringSheets");
    }
    count(view,"ballisticSprays");
    // Stable birth slots use simulation time. Keep a long, sparse ballistic
    // tail of glints; small droplets occupy a wider fan than large drops.
    const int samples=int(std::clamp(14.+std::sqrt(visible*b.scale)*8.+std::sqrt(radius*b.scale)*9.,8.,torn?320.:148.)*
                          std::clamp(particle_limit(view)/720.,.28,1.));
    // Birth cadence cannot depend on the growing leading edge of a new jet.
    const double lifetime=std::clamp((visible*1.35)/speed,.012,torn?2.55:.52);
    for(int i=0;i<samples&&remaining(view)>0;++i){
        const uint32_t id=b.seed+uint32_t(i)*2654435761u;
        const double phase=b.age/lifetime+random(id+2);
        const double u=phase-std::floor(phase),t=u*lifetime;
        if(t>b.age)continue;
        const uint32_t key=id^uint32_t(std::fmod(std::floor(phase),4294967296.))*747796405u;
        const double grain=std::pow(random(key+4),2.1);
        const double slope=(random(key+6)+random(key+8)-1.)*spread*(1.83-1.37*grain);
        const double dx=speed*(.53+.68*random(key+9))*t;
        const auto p=b.point(dx,(random(key+11)*2.-1.)*radius*.87+slope*dx,t,omega);
        const auto dir=(b.out+b.side*float(slope)).rotated(float(omega*t)).normalized();
        const double alpha=lit*load*(.32+.65*grain)*std::pow(1.-u,1.15);
        const float length=float(std::clamp(std::min(dx*.74,speed*.00021)*b.scale,.65,5.2));
        spark(batch,p,dir*length,float((torn?.68:.49)+.69*grain),Color(.84,.91,.97,float(alpha)),
              grain>.19?"liquidLeakDroplets":"flashBoilParticles");
    }
}

// A rupture adds a brief, wider dispersal of fine ejecta. Steady discharge
// remains owned by the live outlet, never a second copy of the same jet.
void cold_burst(EffectBatch& batch,const ShellOutlet& b,double speed,double lost,int samples,double light,double omega){
    if(b.age>=1.2||lost<=0.)return;
    const double opacity=(.12+.88*light)*std::sqrt(lost/(lost+.075))*std::pow(1.-b.age/1.2,1.7);
    for(int i=0;i<samples&&remaining(batch.view)>0;++i){
        const uint32_t k=(b.seed^0x1e35a7bdu)+uint32_t(i)*2654435761u;
        const double t=b.age-.105*random(k+1);
        if(t<0.)continue;
        const double lateral=random(k+3)+random(k+4)-1.;
        const double drift=(random(k+5)+random(k+6)-1.)*1.18+lateral*.12;
        const double distance=speed*(.35+.95*random(k+7))*t;
        const auto pt=b.point(.18*b.radius+distance,lateral*b.radius*.93+drift*distance,t,omega);
        const auto dir=(b.out+b.side*float(drift)).rotated(float(omega*t)).normalized();
        spark(batch,pt,dir*float(std::clamp(speed*b.scale*.00032,.8,6.)),float(.53+.64*random(k+8)),
              Color(.83,.92,1.,float(opacity*(.26+.55*random(k+9)))),"shellFlashBoilParticles");
    }
}
template<class View> Vector2 outlet_arm(const View* view,const Json& part,double orientation,double scale,Vector2 local){
    auto r=rotate(Vec2d{number(part,"x"),number(part,"y")}-view->lighting_com,orientation-number(part,"angle"));
    return local+Vector2(float(r.x*scale),float(-r.y*scale));
}
void shell_effects(EffectBatch& batch,const Json& part,const std::function<Vector2(Vec2d)>& location,
                   double orientation,double scale,double time,uint32_t seed,double light,double omega){
    const double mirror=flag(part,"mirrored")?-1.:1.;
    auto* view=batch.view;
    uint32_t index=0;
    for(const auto& site:part.at("cppSectionDamage")){
        ++index;
        const auto section=text(site,"section");
        const bool external=section=="tank";
        if(!external&&section!="vessel")continue;
        const auto kind=text(site,"openingKind",flag(site,"penetrated")?"pierce":"surface");
        const double radius=number(site,"openingRadiusM",number(site,"radiusM"));
        const double age=time-number(site,"openedAtS",number(site,"timeS"));
        if(kind=="surface"||!(radius>0.)||age<0.||!std::isfinite(radius+age))continue;
        const Vec2d pos{number(site,"x"),number(site,"y")*mirror};
        const auto start=location(pos);
        if(!onscreen(view,start,float((radius*1.4+std::min(112.,age*89.+5.))*scale+160)))continue;
        Vec2d normal=pos-Vec2d{number(site,"cx"),number(site,"cy")*mirror};
        double flow=0.,lost=0.,speed=68.;
        if(!external){
            // Each internal branch draws from a finite paired inventory.
            if(number(site,"bufferKg",1.)>0.&&number(site,"bufferSeconds",1.)>0.){
                flow=number(site,"leakKgS");
                lost=number(site,"lostKg");
            }
        }else if(part.contains("cppTankFluid")&&number(part,"fuelKg")>1.e-9){
            // Physical outlets already carry the mirror transform. Match the
            // closest live opening, not the rate summed over the whole tank.
            const auto& fluid=part.at("cppTankFluid");
            if(auto jets=fluid.find("lastJets");jets!=fluid.end()){
                double nearest=std::max(.025,number(site,"radiusM"));
                for(const auto& jet:*jets){
                    const double delta=std::hypot(pos.x-number(jet,"x"),pos.y-number(jet,"y"));
                    if(delta>nearest)continue;
                    nearest=delta;
                    speed=number(jet,"speedMS");
                    flow=number(jet,"liquidKgS");
                    const auto& n=jet.at("normal");
                    // Use the local normal even on the first paused frame
                    // of an older save whose cached jets used box faces.
                    normal=spherical_outlet_normal(normal,{number(n,"x"),number(n,"y")});
                    lost=std::min(flow*age,number(fluid,"ventedLiquidKg"));
                }
            }
        }
        const bool wet=flow>1.e-8&&lost>0.&&speed>0.&&std::isfinite(flow+lost+speed);
        if(!wet&&age>=2.1)continue;
        if(remaining(view)<=0||!source_room(view))break;
        normal=rotate(normal.length()>1.e-7?normal/normal.length():Vec2d{0.,mirror},orientation);
        const Vector2 out(float(normal.x),float(-normal.y));
        const ShellOutlet outlet{start,out,Vector2(-out.y,out.x)*float(mirror),scale,radius,age,seed^(index*0x9e3779b9u),outlet_arm(view,part,orientation,scale,start-location({}))};
        // Scale the sample count, never the size of the physical opening.
        const double resolution=std::clamp((radius+1.)*scale/85.,.06,1.);
        const double detail=resolution*std::min(1.,particle_limit(view)/720.);
        const double sheet=kind=="melt"?.065:kind=="open"?1.:.23;
        if(wet){
            if(!external){count(view,"fuelJetSources");count(view,"cryogenicJets");}
            if(!external)vacuum_spray(batch,outlet,speed,flow,0.,true,light,omega);
            cold_burst(batch,outlet,speed,lost,int(4+detail*149),light,omega);
        }
        shell_spall(batch,outlet,int(sheet*(9+detail*244)),omega);
    }
}

void tank_jets(EffectBatch& batch,const Json& part,const std::function<Vector2(Vec2d)>& location,double orientation,double scale,double time,uint32_t seed,bool spherical,double light,double omega){
    const auto& fluid=part.at("cppTankFluid");
    auto* view=batch.view;const bool cryogenic=flag(fluid,"cryogenic");int jet_index=0;
    auto jets=fluid.find("lastJets");if(jets==fluid.end())return;
    for(const auto& jet:*jets){
        double liquid=number(jet,"liquidKgS"),vapor=number(jet,"vaporKgS"),flow=liquid+vapor,speed=number(jet,"speedMS");if(flow<1e-8||speed<=0||remaining(view)<=0)continue;
        const Vec2d at{number(jet,"x"),number(jet,"y")};
        Vec2d origin=at;
        double age=time,radius=std::sqrt(std::max(0.,number(jet,"areaM2"))/PI);
        bool torn=false;
        if(spherical&&part.contains("cppSectionDamage")&&!flag(fluid,"completeRupture")){
            const double mirror=flag(part,"mirrored")?-1.:1.;
            double nearest=1.e100;
            for(const auto& zone:part.at("cppSectionDamage")){
                if(text(zone,"section")!="tank"||text(zone,"openingKind")!="open"||!flag(zone,"penetrated"))continue;
                const double r=number(zone,"openingRadiusM");
                const double d=(at-Vec2d{number(zone,"x"),mirror*number(zone,"y")}).length();
                if(r<=0.||d>r+.0001||d>=nearest||radius<.5*r)continue;
                nearest=d;
                const auto mouth=pressure_opening(zone);
                const auto projected=mouth.at(0.,0.);
                origin={projected.x,projected.y*mirror};
                age=std::max(0.,time-number(zone,"openedAtS"));
                torn=true;
            }
            if(torn)radius/=std::sqrt(.90);
        }
        auto start=location(origin);
        const float visibility=float(std::max(260.,(radius+std::min(age*speed,torn?1.9*speed:40.))*scale));
        if(!onscreen(view,start,visibility)||!source_room(view))continue;
        count(view,"fuelJetSources");if(cryogenic)count(view,"cryogenicJets");
        if(torn)count(view,"tornTankSprays");
        const auto normal=jet.value("normal",Json::object());Vec2d n{number(normal,"x",1),number(normal,"y")};
        if(spherical)n=spherical_outlet_normal(at,n);
        n=rotate(n,orientation);double length=n.length();n=length>1e-10?n/length:Vec2d{1,0};uint32_t jet_seed=seed^uint32_t(++jet_index)*2654435761u;
        const Vector2 out(float(n.x),float(-n.y));
        const ShellOutlet outlet{start,out,Vector2(-out.y,out.x),scale,radius,age,jet_seed,outlet_arm(view,part,orientation,scale,start-location({}))};
        vacuum_spray(batch,outlet,speed,liquid,vapor,cryogenic,light,omega,torn);
    }
}
void released_cloud(EffectBatch& batch,const Json& piece,Vector2 center,Vec2d base,double scale,double time){
    const auto found=piece.find("cppDestructionCloud");if(found==piece.end()||!found->is_object())return;const auto& cloud=*found;
    double age=time-number(cloud["birthState"],"t"),life=number(cloud,"lifetimeS"),speed=number(cloud,"expansionMS");if(age<0||age>=life||life<=0||speed<=0)return;
    auto state=destruction_cloud_state(cloud,time);Vector2 origin=center+Vector2(float((state.x-base.x)*1000*scale),float(-(state.y-base.y)*1000*scale));double initial=number(cloud,"initialRadiusM"),extent=initial+speed*age;
    auto* view=batch.view;if(!onscreen(view,origin,float(extent*scale+80))||remaining(view)<=0||!source_room(view))return;
    double released=1.;if(piece.contains("cppTankFluid")){const auto& fluid=piece["cppTankFluid"];released=std::clamp((number(fluid,"ventedLiquidKg")+number(fluid,"ventedVaporKg")-number(cloud,"previouslyVentedKg"))/std::max(1e-12,number(cloud,"mediumKg")),0.,1.);}
    if(released<=0)return;uint32_t seed=hash(text(piece,"id"))^0x9e3779b9u;int full=std::clamp(int(28+std::log1p(number(cloud,"scatterKg"))*8),28,72),amount=extent*scale<10?6:extent*scale<35?12:full;if(amount<full)count(view,"mergedParticleClouds");
    // A filled, freely expanding distribution of droplets/ice. There is no
    // atmospheric pressure wave, smoke ring, light source, or extra rigid body.
    count(view,text(cloud,"kind")=="cryogenic-droplets"?"cryogenicRuptureClouds":"cabinDecompressionClouds");
    // Game optical assumptions: fine cabin ice crystals have a larger mass
    // extinction coefficient (300 m2/kg) than the coarse cryogenic droplets
    // (30 m2/kg). These are display choices, not calibrated measured optics;
    // neither choice changes the finite moisture/fuel mass, speed or lifetime.
    double extinction=text(cloud,"kind")=="cabin-ice-crystals"?300.:30.;
    for(int i=0;i<amount&&remaining(view)>0;++i){uint32_t key=seed+uint32_t(i)*747796405u;double azimuth=2*PI*random(key+1),z=random(key+3)*2-1,radial=std::sqrt(std::max(0.,1-z*z))*(.18+.82*std::cbrt(random(key+5))),travel=extent*radial;Vector2 at=origin+Vector2(float(std::cos(azimuth)*travel*scale),float(std::sin(azimuth)*travel*scale));
        double radius_m=(initial*.48+speed*age*(.065+.045*random(key+7))),physical_area=PI*radius_m*radius_m,share=number(cloud,"scatterKg")*released/amount,opacity=-std::expm1(-extinction*share/std::max(.0001,physical_area));float alpha=float(std::min(.42,opacity*.65)*std::pow(1-age/life,.65));if(alpha<.002||!reserve_particle(view,at,float(radius_m*scale+30)))continue;
        count(view,"ruptureIceParticles");batch.radial(at,float(std::clamp(radius_m*scale,.7,160.)),Color(.91,.96,1,alpha),true);
    }
}
}
// This cache holds one complete prepared artwork template per immutable source.
// A lease pins the entry for the synchronous draw and isolates nested draws of
// the same source. Each shard still supplies its own exact clip and live heat.
struct FragmentSourceEntry {
    Json source,parts;FragmentMeshKeyCache mesh_key;size_t bytes=0;uint64_t used=0;bool drawing=false;
    const Simulation* source_owner=nullptr;uint64_t source_epoch=0,source_handle=0;
};
struct ResolvedFragmentSource {
    const Json* source=nullptr;const Simulation* owner=nullptr;uint64_t epoch=0,handle=0;
};
ResolvedFragmentSource resolve_fragment_source(const Simulation* world,const Json& piece){
    const auto stored=piece.find("fragmentSource");if(stored==piece.end())return {};
    if(stored->is_object())return {&*stored,nullptr,0,0};
    if(!world||!stored->is_number_unsigned())return {};
    const auto* source=world->debris_visual_source(piece);if(!source||!source->is_object())return {};
    return {source,world,world->debris_visual_epoch(),stored->get<uint64_t>()};
}
std::map<std::string,std::shared_ptr<FragmentSourceEntry>> fragment_sources;
const Catalog* fragment_source_catalog=nullptr;uint64_t fragment_source_epoch=0,fragment_source_serial=0,fragment_source_builds=0,fragment_source_hits=0;
uint64_t fragment_source_bank_hits=0,fragment_source_deep_checks=0,fragment_source_bank_rebindings=0;
size_t fragment_source_bytes=0,fragment_source_peak_bytes=0;constexpr size_t fragment_source_budget=128*1024*1024,fragment_source_limit=1024;
Json oversized_fragment_source;
void clear_fragment_source_cache(){
    fragment_sources.clear();oversized_fragment_source=Json();fragment_source_bytes=fragment_source_peak_bytes=0;
    fragment_source_catalog=nullptr;fragment_source_epoch=fragment_source_serial=fragment_source_builds=fragment_source_hits=0;
    fragment_source_bank_hits=fragment_source_deep_checks=fragment_source_bank_rebindings=0;
}
class FragmentDrawingParts {
    std::shared_ptr<FragmentSourceEntry> entry;
    Json nested;
    Json* value=nullptr;
    bool borrowed=false;
public:
    FragmentDrawingParts(std::shared_ptr<FragmentSourceEntry> source,const Json& piece,bool detailed):entry(std::move(source)){
        if(entry->drawing){nested=entry->parts;value=&nested;}
        else{borrowed=true;value=&entry->parts;}
        auto& part=(*value)[0];auto& clip=part["cppFragmentClip"];clip=Json::array();
        const auto& polygon=piece.at("fragmentPolygon");clip.get_ref<Json::array_t&>().reserve(polygon.size());
        const double x=number(piece,"fragmentOriginX"),y=number(piece,"fragmentOriginY");
        for(const auto& q:polygon)clip.push_back({{"x",number(q,"x")+x},{"y",number(q,"y")+y}});
        part["cppFragmentSurfaceOnly"]=!detailed;part["temperatureK"]=number(piece,"temperatureK",285);
        part["cppFragmentVariationSeed"]=visual::fragment_variation_seed(piece);
        // Submission opacity is never an inherited property of a sibling.
        const auto initial_opacity=entry->source.find("cppFragmentOpacity");
        if(initial_opacity==entry->source.end())part.erase("cppFragmentOpacity");else part["cppFragmentOpacity"]=*initial_opacity;
        if(borrowed)entry->drawing=true;
    }
    FragmentDrawingParts(const FragmentDrawingParts&)=delete;
    FragmentDrawingParts& operator=(const FragmentDrawingParts&)=delete;
    ~FragmentDrawingParts(){if(borrowed)entry->drawing=false;}
    Json& parts(){return *value;}
    FragmentMeshKeyCache& mesh_key_cache(){return entry->mesh_key;}
};
FragmentDrawingParts fragment_drawing_parts(const Catalog& catalog,const Json& piece,const ResolvedFragmentSource& resolved,bool detailed){
    if(fragment_source_catalog!=&catalog||fragment_source_epoch!=catalog.definition_epoch()){
        clear_fragment_source_cache();fragment_source_catalog=&catalog;fragment_source_epoch=catalog.definition_epoch();
    }
    if(!resolved.source||!resolved.source->is_object())throw std::invalid_argument("Fragment drawing requires resolved artwork");
    const auto& source=*resolved.source;
    const auto id=text(source,"id",text(piece,"sourcePartId",text(piece,"id")));
    auto found=fragment_sources.find(id);
    const bool immutable_hit=found!=fragment_sources.end()&&resolved.owner&&resolved.epoch&&resolved.handle&&
        found->second->source_owner==resolved.owner&&found->second->source_epoch==resolved.epoch&&found->second->source_handle==resolved.handle;
    if(found!=fragment_sources.end()&&!immutable_hit){
        ++fragment_source_deep_checks;
        if(found->second->source!=source){fragment_source_bytes-=found->second->bytes;fragment_sources.erase(found);found=fragment_sources.end();}
    }
    std::shared_ptr<FragmentSourceEntry> entry;
    if(found==fragment_sources.end()){
        entry=std::make_shared<FragmentSourceEntry>();entry->source=source;
        auto prepared=source;strip_fragment_emitters(prepared);
        prepared["health"]=std::max(.1,number(catalog.definition(prepared),"hp")*.7);
        entry->parts=Json::array({std::move(prepared)});
        // Reserve also for the largest accepted (128 point) per-shard clip.
        entry->bytes=(entry->source.dump().size()+entry->parts.dump().size()+id.size())*16+32768+2*entry->source.dump().size()+256;
        while(!fragment_sources.empty()&&(fragment_sources.size()>=fragment_source_limit||entry->bytes>fragment_source_budget-fragment_source_bytes)){
            auto oldest=std::min_element(fragment_sources.begin(),fragment_sources.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});
            fragment_source_bytes-=oldest->second->bytes;fragment_sources.erase(oldest);
        }
        if(entry->bytes<=fragment_source_budget){fragment_source_bytes+=entry->bytes;fragment_source_peak_bytes=std::max(fragment_source_peak_bytes,fragment_source_bytes);fragment_sources.emplace(id,entry);}
        ++fragment_source_builds;
    }else{entry=found->second;++fragment_source_hits;if(immutable_hit)++fragment_source_bank_hits;else if(resolved.owner)++fragment_source_bank_rebindings;}
    // A matching bank handle is immutable only inside its owner's unique world
    // epoch. Inline/COW drawings deliberately clear the stamp and revalidate.
    entry->source_owner=resolved.owner;entry->source_epoch=resolved.epoch;entry->source_handle=resolved.handle;
    entry->used=++fragment_source_serial;
    return FragmentDrawingParts(std::move(entry),piece,detailed);
}
FragmentDrawingParts fragment_drawing_parts(const Catalog& catalog,const Json& piece,bool detailed){
    return fragment_drawing_parts(catalog,piece,resolve_fragment_source(nullptr,piece),detailed);
}
namespace {
struct CachedFractureBurst {visual::FractureBurst burst;uint64_t used=0;};
std::map<std::tuple<uint32_t,double,int>,CachedFractureBurst> fracture_bursts;
uint64_t fracture_burst_serial=0,fracture_burst_builds=0;
const visual::FractureBurst& fracture_burst_for(uint32_t seed,double radius,visual::FractureStyle style){
    const auto key=std::make_tuple(seed,radius,int(style));auto found=fracture_bursts.find(key);
    if(found==fracture_bursts.end()){
        if(fracture_bursts.size()>=512){auto oldest=std::min_element(fracture_bursts.begin(),fracture_bursts.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});fracture_bursts.erase(oldest);}
        found=fracture_bursts.emplace(key,CachedFractureBurst{visual::fragment_fracture_burst(seed,radius,style),0}).first;++fracture_burst_builds;
    }
    found->second.used=++fracture_burst_serial;return found->second.burst;
}
void draw_fragment_fracture_burst(EffectBatch& batch,const Catalog& catalog,const Json& piece,const Json& source,Vector2 at,double angle,double scale,float opacity){
    const double age=number(piece,"age",99.),radius=number(piece,"fragmentRadiusM");
    if(!std::isfinite(age)||!std::isfinite(radius)||age<0||age>=.75||radius<=0||scale<=0||radius*scale<2||remaining(batch.view)<=0)return;
    const auto polygon=piece.find("fragmentPolygon");if(polygon==piece.end()||!polygon->is_array()||polygon->size()<3||polygon->size()>128)return;
    if(!source_room(batch.view))return;
    const auto& definition=catalog.definition(source);const auto material=impact_material(catalog,source,definition);
    const auto style=visual::fracture_style(source,definition,catalog.materials);const auto seed=visual::fragment_variation_seed(piece);
    const auto& burst=fracture_burst_for(seed,radius,style);const auto heat=thermal_emission(number(piece,"temperatureK",285),material.emissivity);
    for(int i=0;i<burst.count&&remaining(batch.view)>0;++i){const auto& chip=burst.chips[size_t(i)];const auto sample=visual::sample_fracture_chip(chip,age);if(!sample.visible)continue;
        const size_t edge=std::min(polygon->size()-1,size_t(chip.edge_pick*polygon->size()));const auto& first=(*polygon)[edge];const auto& last=(*polygon)[(edge+1)%polygon->size()];
        const Vec2d a{number(first,"x"),number(first,"y")},b{number(last,"x"),number(last,"y")};const auto local=a+(b-a)*chip.edge_fraction+sample.offset_m;
        const auto offset=rotate(local,angle);const auto position=at+Vector2(float(offset.x*scale),float(-offset.y*scale));
        if(!reserve_particle(batch.view,position))continue;
        Color body=material.cold.lerp(material.edge,float(.18+.30*visual::fragment_noise(seed+uint32_t(i)*17)));
        if(heat.visible)body=body.lerp(Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2])),float(heat.intensity));
        body.a=float(sample.opacity*opacity*.9);Color edge_color=material.edge;edge_color.a=body.a;Color dark=body;dark.r*=.42f;dark.g*=.42f;dark.b*=.42f;
        for(int j=0;j<chip.vertices;++j){const auto u=rotate(chip.polygon[size_t(j)]*chip.radius_m,angle+sample.angle),v=rotate(chip.polygon[size_t((j+1)%chip.vertices)]*chip.radius_m,angle+sample.angle);batch.triangle(position,position+Vector2(float(u.x*scale),float(-u.y*scale)),position+Vector2(float(v.x*scale),float(-v.y*scale)),body,j%2?edge_color:dark,j%2?dark:edge_color);}
        count(batch.view,"randomFractureChips");
    }
    count(batch.view,"randomFractureSources");batch.view->effect_counts["fractureBurstCacheEntries"]=fracture_bursts.size();batch.view->effect_counts["fractureBurstPlanBuilds"]=fracture_burst_builds;
}
}
#include "impact_effect_selftest.inc"
void MoonFlightApp::draw_part_effects(MoonFlightCanvas* view,const Json& parts,Vector2 origin,double scale,double angle,double time){
    if(!catalog||scale<=0)return;const bool lab=view->context=="laboratory_scene",effects=lab||flag(preferences,"showEffects",true),particles=effects&&(lab?bool(get_meta("lab_particles",true)):flag(preferences,"showParticles",true));if(!effects)return;EffectBatch batch(view);particle_limit(view);
    double jet_light=lab?1.:-1.;
    for(const auto& p:parts){if((flag(p,"destroyed")&&!flag(p,"cppArmorWreck"))||!flag(p,"attached",true))continue;const auto& d=catalog->definition(p);double w=number(d,"width"),h=number(d,"height"),part_angle=number(p,"angle"),orientation=angle+part_angle;auto location=[&](Vec2d q){q=rotate(q,part_angle)+Vec2d{number(p,"x"),number(p,"y")};q=rotate(q,angle);return origin+Vector2(float(q.x*scale),float(-q.y*scale));};auto center=location({});if(!onscreen(view,center,float(std::hypot(w,h)*scale*.5+320))){count(view,"culledEffectParts");continue;}auto seed=hash(text(p,"id"));
        if(particles&&!lab&&p.contains("separationTimeS")){
            // Each half emits small cold flecks from its cut face. A fixed
            // seed and simulation time keep the spray stable during pause.
            const double age=time-number(p,"separationTimeS");
            const bool radial=text(d,"separationMode")=="radial";
            const double span=radial?w:h;
            if(age>=0.&&age<.88&&span*scale>3.&&source_room(view)){
                const double side=number(p,"separationHalf")*(radial&&flag(p,"mirrored")?-1.:1.);
                const int amount=std::clamp(8+int(std::sqrt(span)*3.),10,24);
                const double speed=std::clamp(std::sqrt(span)*1.6,1.4,10.);
                for(int i=0;i<amount&&remaining(view)>0;++i){
                    const auto key=seed+uint32_t(i)*743u;
                    const double life=.38+.5*random(key+1);
                    const double t=age-random(key+2)*.045;
                    if(t<0||t>=life)continue;
                    const double sign=i%2?1.:-1.;
                    const double start=sign*(radial?saddle_offset(span,(i/2)%2):span*(.1+.39*random(key+3)));
                    const double along=sign*speed*(.32+random(key+4));
                    const double across=speed*(random(key+5)-.5)*.64;
                    const double edge=-side*(radial?h:w)*.5;
                    auto fleck=[&](double dt){
                        double x=edge+across*dt,y=start+along*dt;
                        return location(radial?Vec2d{y,x}:Vec2d{x,y});
                    };
                    const auto at=fleck(t);
                    const double fade=1.-t/life;
                    spark(batch,at,(at-fleck(t-.009)).limit_length(4.2f),
                          float(std::clamp(.014*scale,.85,2.1)*(.8+.45*random(key+6))),
                          Color(.96f,.98f,1.f,float((.7+.3*random(key+7))*fade*(2.-fade))),"separationFlecks");
                }
            }
        }
        const bool radiator=text(d,"category")=="thermal",open_radiator=radiator&&text(p,"radiatorMaterialId",text(d,"radiatorMaterialId"))=="graphite-copper";double pulse_age=time-number(p,"cppPulseTimeS",-100);bool pulse=pulse_age>=0&&pulse_age<.35&&number(p,"cppPulseAbsorbedJ")>0;
        if(radiator&&!open_radiator){
            int samples=std::max(w,h)*scale<12?1:PANEL_THERMAL_NODES;double sign=panel_root_sign(p);
            for(int j=0;j<samples;++j){double u=(j+.5)/samples;Vec2d q{0,(sign<0?u-.5:.5-u)*h};if(flag(p,"mirrored"))q.y=-q.y;auto emission=panel_thermal_emission(panel_local_temperature(p,u),number(d,"emissivity",.8));if(!emission.visible)continue;
                if(glow(batch,location(q),float(std::clamp(std::min(w,h/samples)*scale*.65+3,2.,95.)),Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*(pulse?.72+.28*std::exp(-pulse_age/.12):.72)))))count(view,pulse?"nuclearHeatedSurfaceGlow":"thermalGlow");
            }
        }else if(!radiator){
            auto emission=thermal_emission(weapon_body_temperature(p,d),number(d,"emissivity",.8));if(emission.visible){Color color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*.72));int samples=std::clamp(int(std::ceil(std::max(w,h)/std::max(.01,std::min(w,h)))),1,6);if(std::max(w,h)*scale<12)samples=1;for(int j=0;j<samples;++j){double along=(double(j)+.5)/samples-.5;Vec2d q=w>h?Vec2d{along*w*.8,0}:Vec2d{0,along*h*.8};if(glow(batch,location(q),float(std::clamp(std::min(w,h)*scale*.85+6,3.,125.)),color))count(view,"thermalGlow");}}
            if(d.contains("gunId")){
                auto barrel=thermal_emission(weapon_local_temperature(p,d),number(d,"emissivity",.8));
                if(barrel.visible&&barrel.intensity>emission.intensity){
                    Vec2d q=rotate({w*.32,0},number(p,"gunAimAngle"));double radius=h*.09;
                    if(is_ciws_definition(d)){const auto& geometry=ciws_geometry(d);q=ciws_layer_point(d,CiwsLayer::Elevating,geometry.pivot+(geometry.muzzle-geometry.pivot)*.94,number(p,"gunAimAngle"));radius=std::min(w,h)*.06;}
                    const bool exposed=part_view_indicator_visible(*this,view,p,q);if(flag(p,"mirrored"))q.y=-q.y;
                    if(exposed&&glow(batch,location(q),float(std::clamp(radius*scale*2.5+2,2.,45.)),Color(float(barrel.rgb[0]),float(barrel.rgb[1]),float(barrel.rgb[2]),float((barrel.intensity-emission.intensity)*.46))))count(view,"weaponBarrelThermalGlow");
                }
            }
            if(pulse){auto peak=thermal_emission(number(p,"cppPulseTemperatureK",number(p,"temperatureK",285)),number(d,"emissivity",.8));if(peak.visible){auto face=text(p,"cppPulseFace");Vec2d q=face=="front"?Vec2d{w*.43,0}:face=="back"?Vec2d{-w*.43,0}:face=="top"?Vec2d{0,h*.43}:Vec2d{0,-h*.43};if(glow(batch,location(q),float(std::clamp(std::min(w,h)*scale*.65+8,5.,150.)),Color(float(peak.rgb[0]),float(peak.rgb[1]),float(peak.rgb[2]),float(peak.intensity*std::exp(-pulse_age/.12)))))count(view,"nuclearHeatedSurfaceGlow");}}
        }
        if(number(d,"capacityWh")>0&&!is_battery_definition(d)){
            // The soft halo and its bright emitter are submitted after hulls.
            // They need the same armor visibility test as the cached LED mesh.
            if(!part_view_indicator_visible(*this,view,p,{-w*.33,h*.25}))count(view,"batteryIndicatorOccluded");
            else{bool supply=!flag(p,"electronicsFailed")&&!flag(p,"thermalRunaway")&&number(p,"chargeWh",number(d,"capacityWh"))>1e-8;Vec2d led{-w*.33,h*.25*(flag(p,"mirrored")?-1:1)};auto at=location(led);float radius=float(std::max(.65,std::min(w,h)*.055*scale));if(supply){if(glow(batch,at,radius*2.8f,Color(1,.08,.08,.8)))count(view,"batteryGlow");}batch.radial(at,radius,supply?Color(1,.14,.14):Color(.33,.15,.15));count(view,"batteryIndicatorBodies");}
        }
        if(!particles||remaining(view)<=0)continue;
        bool fragment_surface=p.contains("cppFragmentClip")||flag(p,"cppFragment")||flag(p,"cppFluidRemnant"),modeled_fuel=p.contains("cppTankFluid");
        const bool shell=!fragment_surface&&p.contains("cppSectionDamage")&&(d.contains("fusionVariant")||d.contains("sphereVariant"));
        const auto& st=view->lighting_state;
        const bool venting=!fragment_surface&&modeled_fuel&&number(p,"fuelKg")>1e-9&&
            p["cppTankFluid"].contains("lastJets")&&!p["cppTankFluid"]["lastJets"].empty();
        if(jet_light<0.&&(venting||shell))jet_light=part_sunlight_factor({st.x,st.y},st.t);
        if(venting)tank_jets(batch,p,location,orientation,scale,time,seed,d.contains("sphereVariant"),jet_light,st.omega);
        if(shell)shell_effects(batch,p,location,orientation,scale,time,seed,jet_light,st.omega);
        bool fuel=!fragment_surface&&!modeled_fuel&&number(p,"leakKgS")>0&&number(p,"fuelKg")>0,air=!fragment_surface&&number(p,"pressureLeakKPaS")>0&&number(p,"pressureKPa",101.3)>0,battery=!fragment_surface&&flag(p,"thermalRunaway");
        if((fuel||air||battery)&&source_room(view)){Vec2d nozzle{-w*.45,0};for(const auto& site:p.value("cppImpactSites",Json::array()))if(flag(site,"penetrated")){nozzle={number(site,"x"),number(site,"y")};break;}auto start=location(nozzle);double heading=battery?orientation+PI/2:angle+number(p,"leakAngle",part_angle)+PI,life=battery?.65:air?1.2:1.6;int full=battery?28:air?20:32,amount=scale<3?2:scale<12?full/2:full;double rate=full/life;if(amount<full)count(view,"mergedParticleClouds");auto battery_emission=thermal_emission(number(p,"temperatureK",285),.8);
            for(int i=0;i<amount&&remaining(view)>0;++i){int64_t cycle=int64_t(std::floor(time*rate))-i*full/amount;uint32_t n=seed^uint32_t(cycle*747796405ULL);double age=time-double(cycle)/rate;if(age<0||age>=life)continue;double jitter=(random(n+23)-.5)*(battery?1.7:.8),a=heading+jitter,speed=battery?2+random(n+71)*6:air?3+random(n+71)*9:5+random(n+71)*14;Vec2d v{std::cos(a),std::sin(a)};auto at=start+Vector2(float(v.x*age*speed*scale),float(-v.y*age*speed*scale));float fade=float(std::pow(1-age/life,1.7));Color color=battery&&battery_emission.visible?Color(float(battery_emission.rgb[0]),float(battery_emission.rgb[1]),float(battery_emission.rgb[2]),fade*.8f):fuel?Color(.67,.83,.94,fade*.30f):Color(.74,.79,.83,fade*.24f);if(battery||fuel)spark(batch,at,{float(v.x*4),float(-v.y*4)},1.2,color,battery?"batteryParticles":"fuelLeakParticles");else if(reserve_particle(view,at,60)){count(view,fuel?"fuelLeakParticles":"cabinLeakParticles");batch.radial(at,float(std::clamp((.02+age*.12)*scale,.5,14.)),color);}}
            double flash_age=time-number(p,"cppFlashStartS",-100),flash_mass=number(p,"cppFlashInitialKg");if(fuel&&flash_mass>0&&flash_age>=0&&flash_age<2.4){int amount=std::clamp(int(32+flash_mass*3),32,96);if(scale<4)amount=4;else if(scale<12)amount=16;for(int i=0;i<amount&&remaining(view)>0;++i){uint32_t n=seed+i*5137;double delay=random(n+9)*.28,age=flash_age-delay,life=.7+random(n+18)*1.7;if(age<0||age>=life)continue;double a=heading+(random(n+28)-.5)*1.9,speed=8+random(n+38)*34;Vector2 dir(float(std::cos(a)),float(-std::sin(a)));auto at=start+dir*float(age*speed*scale);spark(batch,at,dir*2.f,.84f,Color(.82,.91,.98,float(.48*std::pow(1-age/life,1.5))),"flashBoilParticles");}}
            if(battery&&battery_emission.visible)glow(batch,start,float(std::min(32.,scale*.35)),Color(float(battery_emission.rgb[0]),float(battery_emission.rgb[1]),float(battery_emission.rgb[2]),float(battery_emission.intensity*.8)));
        }
        if(remaining(view)<=0)continue;for(const auto& site:p.value("cppImpactSites",Json::array())){if(remaining(view)<=0)break;State current=view->lighting_state;auto offset=rotate(Vec2d{number(p,"x"),number(p,"y")}-view->lighting_com,current.theta);current.x+=offset.x/1000;current.y+=offset.y/1000;current.vx-=current.omega*offset.y/1000;current.vy+=current.omega*offset.x/1000;current.theta+=part_angle;current.t=time;auto project=[&](State state){return center+Vector2(float((state.x-current.x)*1000*scale),float(-(state.y-current.y)*1000*scale));};uint32_t hit_seed=seed^uint32_t(std::max(0.,number(site,"timeS"))*1000003);impact_cloud(batch,site,current,time,scale,hit_seed,project,"impactParticles",impact_material(*catalog,p,d));}
    }
    view->effect_counts["fragmentSourceCache"]={{"entries",fragment_sources.size()},{"reservedEstimateBytes",fragment_source_bytes},{"budgetBytes",fragment_source_budget},{"builds",fragment_source_builds},{"hits",fragment_source_hits}};
    batch.submit();view->effect_counts["activeParticles"]=view->effect_particle_count;if(view->context!="flight")set_meta("effects_stats",String::utf8(view->effect_counts.dump().c_str()));
}
void MoonFlightApp::draw_laser_effects(MoonFlightCanvas* view,const Json& beams,Vector2 center,double scale,Vec2d base,double time,const FlightOpticalScene* optical){
    const bool lab=view->context=="laboratory_scene";if(scale<=0||!(lab||flag(preferences,"showEffects",true)))return;const bool particles=lab?bool(get_meta("lab_particles",true)):flag(preferences,"showParticles",true);EffectBatch batch(view);particle_limit(view);uint64_t id=view->get_instance_id();if(laser_history.size()>=8&&!laser_history.count(id)){auto oldest=std::min_element(laser_history.begin(),laser_history.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});laser_history.erase(oldest);}auto& history=laser_history[id];history.used=++laser_serial;if(time<history.time-1e-8)history.contacts.clear();history.time=time;
    if(beams.is_array())for(const auto& beam:beams){double stamp=number(beam,"time",-100),age=time-stamp,power=number(beam,"absorbedW");if(age<-.001||age>.18||power<=0)continue;if(optical){
        auto to=beam.find("to");if(to==beam.end()||!optical->line_visible({number(*to,"x"),number(*to,"y")}))continue;
    }std::string key=text(beam,"ownerId")+":"+text(beam,"partId")+":"+text(beam,"targetId")+":"+text(beam,"targetPartId");double duration=std::clamp(number(beam,"absorbedJ")/power,0.,.25);auto found=history.contacts.find(key);if(found==history.contacts.end()){if(history.contacts.size()>=32)continue;LaserContact value{beam,stamp-duration,stamp};value.samples.push_back(beam);history.contacts.emplace(key,std::move(value));}else if(stamp>=found->second.last){auto& value=found->second;if(stamp>value.last+1e-9)value.samples.push_back(beam);else if(!value.samples.empty())value.samples.back()=beam;value.beam=beam;value.last=stamp;while(value.samples.size()>16||(value.samples.size()>1&&stamp-number(value.samples.front(),"time")>.25))value.samples.pop_front();}}
    for(auto it=history.contacts.begin();it!=history.contacts.end();){if(time-it->second.last>.25||time<it->second.first-.01){it=history.contacts.erase(it);continue;}const auto& contact=it->second;const auto& beam=contact.beam;double age=std::max(0.,time-contact.last),power=number(beam,"absorbedW"),temperature=number(beam,"temperatureK",285);auto to=beam.value("to",Json::object());Vec2d position{number(to,"x"),number(to,"y")},motion{number(beam,"vx"),number(beam,"vy")};auto project=[&](Vec2d at){return center+Vector2(float((at.x-base.x)*1000*scale),float(-(at.y-base.y)*1000*scale));};auto hit=project(position+motion*age);double peak_temperature=temperature,peak_power=power;for(const auto& sample:contact.samples){peak_temperature=std::max(peak_temperature,number(sample,"temperatureK",285));peak_power=std::max(peak_power,number(sample,"absorbedW"));}float envelope=float((18+std::sqrt(std::min(peak_power,1e8))*.018)*1.2*.22*scale+80);bool visible=onscreen(view,hit,envelope);if(!visible)for(const auto& sample:contact.samples){auto q=sample.value("to",Json::object());Vec2d at{number(q,"x"),number(q,"y")};at=at+Vec2d{number(sample,"vx"),number(sample,"vy")}*std::max(0.,time-number(sample,"time"));if(onscreen(view,project(at),envelope)){visible=true;break;}}if(!visible){count(view,"culledLaserContacts");++it;continue;}if(!source_room(view)){++it;continue;}auto emission=thermal_emission(temperature,.75);if(age<.12&&emission.visible){
            const float raw=float((.025+std::sqrt(power)*.00018)*scale+3.);
            // In the lab a whole 70 m vessel can fit in one view. Preserve a
            // small optical bloom at that zoom without resizing the aperture.
            const float radius=std::clamp(lab?std::hypot(raw,17.f):raw,3.f,55.f);
            const float light=float(emission.intensity*std::exp(-age/.045));
            const Color tint(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),light*.95f);
            if(glow(batch,hit,radius,tint)){
                count(view,"laserContactGlow");
                if(lab){
                    const float white=std::clamp(light*.82f,0.f,.82f);
                    batch.radial(hit,std::clamp(radius*.20f,2.6f,5.f),
                                 Color(tint.r+(1.f-tint.r)*white,tint.g+(1.f-tint.g)*white,
                                       tint.b+(1.f-tint.b)*white,light));
                }
            }
        }
        if(particles&&peak_temperature>=1100&&peak_power>0&&remaining(view)>0){uint32_t seed=hash(it->first);double rate=std::clamp(std::sqrt(peak_power)*.45,12.,180.),max_life=.22;int full=int(std::ceil(rate*max_life)),amount=scale<2?1:scale<8?std::min(5,full):scale<24?std::min(14,full):full;if(amount<full)count(view,"mergedParticleClouds");int64_t last=int64_t(std::floor(std::min(time,contact.last)*rate));
            for(int i=0;i<amount&&remaining(view)>0;++i){int64_t cycle=last-i*full/amount;double born=cycle/rate,life=.065+random(seed^uint32_t(cycle)*961748941u)*.155,elapsed=time-born;if(born<contact.first-1e-8||elapsed<0||elapsed>life)continue;const Json* birth_beam=&beam;double nearest=INFINITY;for(const auto& sample:contact.samples){double delta=std::abs(number(sample,"time")-born);if(delta<nearest){nearest=delta;birth_beam=&sample;}}double birth_temperature=number(*birth_beam,"temperatureK",285),birth_power=number(*birth_beam,"absorbedW");if(birth_temperature<1100||birth_power<=0)continue;auto dir=birth_beam->value("direction",Json::object()),surface_normal=birth_beam->value("normal",Json::object());Vec2d normal{number(surface_normal,"x",-number(dir,"x")),number(surface_normal,"y",-number(dir,"y"))};double norm=normal.length();normal=norm>1e-10?normal/norm:Vec2d{1,0};auto point_json=birth_beam->value("to",Json::object());Vec2d birth_position{number(point_json,"x"),number(point_json,"y")},birth_motion{number(*birth_beam,"vx"),number(*birth_beam,"vy")};uint32_t n=seed^uint32_t(cycle)*747796405u;double radius=.00005+random(n+1)*.00020,speed=18+std::sqrt(std::min(birth_power,1e8))*.018;Vec2d eject=rotate(normal,(random(n+2)-.5)*1.65)*(speed*(.4+random(n+3)*.8));Vec2d point=birth_position+birth_motion*(born-number(*birth_beam,"time"))+(birth_motion+eject/1000)*elapsed;auto at=project(point);auto heat=thermal_emission(fleck_temperature(birth_temperature,radius,elapsed),.7);if(!heat.visible)continue;Color color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(std::pow(1-elapsed/life,.8)*(.35+.65*heat.intensity)));spark(batch,at,{float(eject.x*scale*.004),float(-eject.y*scale*.004)},float(std::clamp(radius*scale*4,.7,2.)),color,"laserAblationParticles");}
        }++it;
    }
    batch.submit();view->effect_counts["activeParticles"]=view->effect_particle_count;view->effect_counts["laserContactCache"]=history.contacts.size();if(view->context!="flight")set_meta("effects_stats",String::utf8(view->effect_counts.dump().c_str()));
}
void MoonFlightApp::draw_burst_effects(MoonFlightCanvas* view,const Json& events,Vector2 center,double scale,Vec2d base,double time,const FlightOpticalScene* optical){
    const bool lab=view->context=="laboratory_scene";if(!(lab||flag(preferences,"showEffects",true))||!events.is_array()||scale<=0)return;EffectBatch batch(view);particle_limit(view);int drawn=0,drawn_dust=0;
    const bool particles=lab?bool(get_meta("lab_particles",true)):flag(preferences,"showParticles",true);
    if(optical){
        auto& exposure=view->optical_frame;
        const double now=double(Time::get_singleton()->get_ticks_usec())/1e6;
        view->effect_counts["capturedOpticalContacts"]=exposure.contacts_sampled;
        view->effect_counts["opticalContactBudgetDropped"]=exposure.contacts_dropped;
        for(auto& sample:exposure.lights){
            const double age=exposure.presented_age(sample,now);
            auto at=sample.position+sample.velocity_ms*(std::max(0.,time-sample.time)/1000.);
            const auto screen=center+Vector2(float((at.x-base.x)*1000*scale),float(-(at.y-base.y)*1000*scale));
            if(onscreen(view,screen,30)&&optical->line_visible(at)&&draw_kinetic_light(batch,sample.energy,sample.normal,screen,age,scale))
                count(view,"presentedOpticalContacts");
        }
    }
    for(auto it=events.rbegin();it!=events.rend()&&(drawn<12||drawn_dust<24);++it){const auto& event=*it;auto type=text(event,"type");
        if(type=="kinetic-contact"||type=="projectile-intercept"){
            const double age=time-number(event,"time",-100);
            const bool high_energy_strike=(type=="projectile-intercept"&&number(event,"opticalEnergyScaleJ")>100.)||(type=="kinetic-contact"&&number(event,"depositedEnergyJ")>=5e4);
            if(drawn_dust>=24||age<0||age>=(high_energy_strike?.65:.45))continue;
            auto pos=event.find("position");if(pos==event.end())continue;
            auto velocity=event.find("targetSurfaceVelocityMS");if(velocity==event.end())velocity=event.find("targetVelocityMS");
            Vec2d at{number(*pos,"x"),number(*pos,"y")};
            if(velocity!=event.end())at=at+Vec2d{number(*velocity,"x"),number(*velocity,"y")}*(age/1000.);
            Vector2 screen=center+Vector2(float((at.x-base.x)*1000*scale),float(-(at.y-base.y)*1000*scale));
            if(!onscreen(view,screen,float(32.+120.*age*scale)))continue;
            if(optical&&!optical->line_visible(at))continue;
            // A flash at the CCD contact is an observable transient only.
            // Rendering it does not identify or publish the underlying hull.
            const bool already_exposed=optical&&std::any_of(view->optical_frame.lights.begin(),view->optical_frame.lights.end(),[&](const auto& sample){
                return sample.time==number(event,"time")&&sample.position.x==number(*pos,"x")&&sample.position.y==number(*pos,"y");
            });
            bool flash=!already_exposed&&draw_kinetic_contact_flash(batch,event,screen,age,scale);
            bool breakup=particles&&(flag(event,"projectilePowdered")||flag(event,"projectileFragmented")||high_energy_strike);
            if(breakup)projectile_breakup_cloud(batch,event,center,scale,base,time);
            if(flash||breakup)++drawn_dust;
            continue;
        }
        if(type=="part-breakup"){
            const double age=time-number(event,"time",-100);
            const bool reactor=flag(event,"reactor"),battery=flag(event,"battery"),wet=flag(event,"wet");
            const double life=reactor?.55:wet?.48:.40;
            if(drawn>=20||age<0||age>life)continue;
            const auto& position=event.value("position",Json::object());
            const auto& velocity=event.value("velocity",Json::object());
            Vec2d at{number(position,"x")+number(velocity,"x")*age,number(position,"y")+number(velocity,"y")*age};
            Vector2 screen=center+Vector2(float((at.x-base.x)*1000*scale),float(-(at.y-base.y)*1000*scale));
            if(!onscreen(view,screen,280)||(optical&&!optical->line_visible(at))||!source_room(view))continue;
            ++drawn;
            const double e=std::max(1e4,number(event,"energyJ",1e5));
            const double mag=std::clamp(std::log1p(e/4e4)/7.,0.,1.);
            const double part_r=std::max(.4,number(event,"radiusM",1.));
            const float flash=float(std::exp(-age/(life*.28)));
            const float radius_px=float(std::clamp((part_r*1.8+1.2*mag)*scale+10.+26.*mag,8.,135.));
            Color outer=reactor?Color(.76f,.92f,1.f,flash*.92f):wet?Color(.82f,.95f,1.f,flash*.80f):battery?Color(1.f,.76f,.36f,flash*.88f):Color(1.f,.86f,.58f,flash*.84f);
            Color core(1.f,.97f,.90f,flash*.95f);
            glow(batch,screen,radius_px,outer);
            glow(batch,screen,std::max(5.f,radius_px*.38f),core);
            if(particles&&age<.45&&remaining(view)>0){
                const double dust_mass=std::clamp(number(event,"massKg",20.)*.001,2e-4,.05);
                State birth{number(position,"x"),number(position,"y"),number(velocity,"x"),number(velocity,"y"),0,0,number(event,"time")};
                const uint32_t seed=hash(text(event,"partId"))^uint32_t(std::max(0.,birth.t)*1000003);
                const double ang=random(seed+5)*2*PI;
                Json burst_site={{"kind","projectile-fragment"},{"timeS",birth.t},{"x",0.},{"y",0.},{"radiusM",std::min(.35,part_r*.25)},{"incidentJ",std::max(e,2e5)},{"visualEjectaEnergyJ",std::min(e*.01,.5*dust_mass*48.*48.)},{"effectiveEjectaMassKg",dust_mass},{"temperatureK",reactor?2400.:2250.},{"normalLocal",{{"x",std::cos(ang)},{"y",std::sin(ang)}}},{"relativeVelocityLocalMS",{{"x",-std::cos(ang)*160.},{"y",-std::sin(ang)*160.}}},{"birthState",state_to_json(birth)}};
                auto project=[&](State state){return center+Vector2(float((state.x-base.x)*1000*scale),float(-(state.y-base.y)*1000*scale));};
                impact_cloud(batch,burst_site,birth,time,scale,seed,project,"breakupParticles",impact_material_family("steel"));
            }
            continue;
        }
        if(drawn>=20)continue;bool nuclear=type=="nuclear-burst";if(!nuclear&&type!="fragment-burst")continue;double age=time-number(event,"time",-100),life=nuclear?.45:.38;if(age<0||age>life)continue;const auto& position=event.value("position",Json::object());const auto& velocity=event.value("velocity",Json::object());Vec2d at{number(position,"x")+number(velocity,"x")*age,number(position,"y")+number(velocity,"y")*age};Vector2 screen=center+Vector2(float((at.x-base.x)*1000*scale),float(-(at.y-base.y)*1000*scale));if(!onscreen(view,screen,320)||(optical&&!optical->line_visible(at))||!source_room(view))continue;++drawn;count(view,nuclear?"nuclearBurst":"fragmentBurst");float flash=float(std::exp(-age/(nuclear?.075:.09)));const double burst_energy=number(event,"chemicalEnergyJ",number(event,"ejectionBudgetJ",number(event,"kineticEnergyJ",1e5)));const double burst_scale=std::clamp(std::log1p(burst_energy/5e4)/6.,0.,1.);glow(batch,screen,float(std::clamp((nuclear?8.:(.9+1.8*burst_scale))*scale+8+16*burst_scale,6.,nuclear?240.:95.)),nuclear?Color(1,.96,.86,flash*.95f):Color(1,.86,.62,flash*float(.62+.28*burst_scale)));
        if(!nuclear&&particles&&age<.38&&remaining(view)>0){
            const double heading=number(event,"headingRad",0.);
            const double dust_mass=std::clamp(number(event,"sourceMassKg",.2)*.01,1e-4,.05);
            State birth{number(position,"x"),number(position,"y"),number(velocity,"x"),number(velocity,"y"),0,0,number(event,"time")};
            Json burst_site={{"kind","projectile-fragment"},{"timeS",birth.t},{"x",0.},{"y",0.},{"radiusM",.05},{"incidentJ",std::max(burst_energy,1e5)},{"visualEjectaEnergyJ",std::min(burst_energy*.005,.5*dust_mass*140.*140.)},{"effectiveEjectaMassKg",dust_mass},{"temperatureK",2200.},{"normalLocal",{{"x",std::cos(heading)},{"y",std::sin(heading)}}},{"relativeVelocityLocalMS",{{"x",-std::cos(heading)*200.},{"y",-std::sin(heading)*200.}}},{"birthState",state_to_json(birth)}};
            auto project=[&](State state){return center+Vector2(float((state.x-base.x)*1000*scale),float(-(state.y-base.y)*1000*scale));};
            impact_cloud(batch,burst_site,birth,time,scale,hash(text(event,"projectileId"))^0x51a3f2d1u,project,"projectileDustParticles",impact_material_family("steel"));
        }
        // Vacuum has neither a slow atmospheric shock ring nor persistent fire.
        // Physical casing/shards are drawn from core debris/projectile state.
    }
}
void MoonFlightApp::draw_damage_debris(MoonFlightCanvas* view,const Json& pieces,Vector2 center,double scale,Vec2d base,double time,const FlightOpticalScene* optical){
    const bool profile_fragments=sim&&flag(sim->settings,"profileCombatSystems");
    struct HullSourceCoverage {std::set<std::string> all,live,eligible,proven_void;};
    std::unique_ptr<HullSourceCoverage> hull_coverage;
    if(view->context=="flight"&&sim&&sim->settings.contains("hullFragmentBenchmark"))hull_coverage=std::make_unique<HullSourceCoverage>();
    const bool lab=view->context=="laboratory_scene",effects=lab||flag(preferences,"showEffects",true),particles=(lab?bool(get_meta("lab_particles",true)):flag(preferences,"showParticles",true))&&effects;EffectBatch batch(view);particle_limit(view);int rendered=0;std::set<std::pair<int,int>> distant_cells;std::set<std::string> material_sources,drawn_sources,represented_sources;
    for(const auto& piece:pieces){count(view,"debrisRecordsVisited");const bool live_fragment=flag(piece,"cppFragment")&&!flag(piece,"destroyed");if(live_fragment)count(view,"liveFragmentRecordsVisited");
        if(hull_coverage&&flag(piece,"cppFragment")){
            std::string id=text(piece,"sourcePartId");
            if(!piece.contains("sourcePartId")){const auto resolved=resolve_fragment_source(sim.get(),piece);id=resolved.source?text(*resolved.source,"id",text(piece,"id")):text(piece,"id");}
            hull_coverage->all.insert(id);if(live_fragment)hull_coverage->live.insert(id);
        }
        auto stored_state=piece.find("s");const auto& state=stored_state==piece.end()?piece:*stored_state;Vector2 at=center+Vector2(float((number(state,"x")-base.x)*1000*scale),float(-(number(state,"y")-base.y)*1000*scale));if(optical&&!optical->visible_fragment(piece,{number(state,"x"),number(state,"y")})){count(view,"opticallyHiddenDebrisRecords");if(live_fragment)count(view,"opticallyHiddenPhysicalFragments");continue;}if(particles)released_cloud(batch,piece,center,base,scale,time);double pixels=number(piece,"fragmentRadiusM")*scale;const float cull_margin=flag(piece,"destroyed")?180.f:float(pixels+12);if(!onscreen(view,at,cull_margin)){count(view,"culledFragments");if(live_fragment)count(view,"culledPhysicalFragments");continue;}
        const float opacity=fragment_visual_opacity(sim.get(),piece);
        // A destroyed whole-tank record owns finite fluid only. It has no
        // surviving shell/nozzle to draw a persistent directed jet from.
        if(flag(piece,"cppFragment")&&!flag(piece,"destroyed")){if(opacity<=0){count(view,"expiredVisualFragments");continue;}count(view,"visiblePhysicalFragments");const auto resolved_source=resolve_fragment_source(view->context=="flight"?sim.get():nullptr,piece);const auto source_id=text(piece,"sourcePartId",resolved_source.source?text(*resolved_source.source,"id"):text(piece,"id"));if(!resolved_source.source&&(hull_coverage||piece.contains("fragmentSource")))count(view,"unresolvedFragmentSources");if(hull_coverage)hull_coverage->eligible.insert(source_id);if(pixels<2){auto cell=std::make_pair(int(std::floor(at.x/8)),int(std::floor(at.y/8)));if(!distant_cells.insert(cell).second){count(view,"mergedDistantFragments");represented_sources.insert(source_id);continue;}Color color(.52,.57,.59,.9);auto heat=thermal_emission(number(piece,"temperatureK",285),.6);if(effects&&heat.visible)color=color.lerp(Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),1),float(heat.intensity));color.a*=opacity;batch.radial(at,float(std::max(.7,pixels)),color);++rendered;count(view,"solidFragments");count(view,"tinyPhysicalFragments");drawn_sources.insert(source_id);represented_sources.insert(source_id);continue;}
            PackedVector2Array polygon;for(const auto& vertex:piece.value("fragmentPolygon",Json::array())){auto q=rotate(Vec2d{number(vertex,"x"),number(vertex,"y")},number(state,"theta"));polygon.push_back(at+Vector2(float(q.x*scale),float(-q.y*scale)));}if(polygon.size()<3||polygon.size()>128){count(view,"invalidVisualFragments");continue;}count(view,"resolvedPhysicalFragments");
            if(resolved_source.source){const auto source_begin=profile_fragments?Time::get_singleton()->get_ticks_usec():0;const bool detailed=pixels>=8&&number(view->effect_counts,"detailedFragments")<detailed_fragment_limit;auto source_lease=fragment_drawing_parts(*catalog,piece,resolved_source,detailed);auto& source_parts=source_lease.parts();auto offset=rotate({number(piece,"fragmentOriginX"),number(piece,"fragmentOriginY")},number(state,"theta"));State lit=state_from_json(state);lit.x-=offset.x/1000;lit.y-=offset.y/1000;// Preserve the material for every resolved shard. Only extra fittings
            // consume the detail budget. A shard needs no whole-ship shadow
            // union, and its cached source-space mesh survives motion/spin.
            source_parts[0]["cppFragmentOpacity"]=opacity;
            if(profile_fragments)view->effect_counts["fragmentSourcePreparationUs"]=number(view->effect_counts,"fragmentSourcePreparationUs")+Time::get_singleton()->get_ticks_usec()-source_begin;
            const auto meshes_before=view->part_visual_meshes.size();
            const auto proven_voids_before=number(view->effect_counts,"proxyOnlyVoidPhysicalFragments")+number(view->effect_counts,"punctureRemovedPhysicalFragments");
            {
            struct LightingRestore {MoonFlightCanvas* view;const Json* parts;State state;Vec2d com;~LightingRestore(){view->lighting_parts=parts;view->lighting_state=state;view->lighting_com=com;}} restore{view,view->lighting_parts,view->lighting_state,view->lighting_com};
            view->lighting_parts=&source_parts;view->lighting_state=lit;view->lighting_com={};
            {FragmentMeshKeyScope key_scope(source_parts[0],source_lease.mesh_key_cache());ReadonlyDefinitionPin definition_pin(*catalog,source_parts[0]);
            draw_part_detail(view,source_parts[0],at-Vector2(float(offset.x*scale),float(-offset.y*scale)),scale,number(state,"theta"));}
            }
            if(view->part_visual_meshes.size()==meshes_before){const bool proven=number(view->effect_counts,"proxyOnlyVoidPhysicalFragments")+number(view->effect_counts,"punctureRemovedPhysicalFragments")>proven_voids_before;if(!proven)count(view,"materialFragmentsWithoutMesh");else if(hull_coverage)hull_coverage->proven_void.insert(source_id);auto& examples=view->effect_counts[proven?"provenEmptyFragmentExamples":"materialFragmentsWithoutMeshExamples"];if(examples.is_null())examples=Json::array();if(examples.size()<16)examples.push_back({{"id",text(piece,"id")},{"source",source_id},{"typeId",text(piece,"typeId")},{"radiusPixels",pixels},{"clip",source_parts[0].value("cppFragmentClip",Json::array())}});continue;}
            count(view,"materialFragmentMeshSubmissions",int(view->part_visual_meshes.size()-meshes_before));
            if(particles&&flag(preferences,"fragmentVariation",true))draw_fragment_fracture_burst(batch,*catalog,piece,*resolved_source.source,at,number(state,"theta"),scale,opacity);
            if(effects&&number(piece,"age",99.)<2.2){
                const auto heat=thermal_emission(number(piece,"temperatureK",285),.65);
                if(heat.visible)glow(batch,at,float(std::clamp(pixels*1.6+3.,3.,46.)),Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.42*opacity)));
            }
            ++rendered;count(view,"solidFragments");count(view,"materialFragments");material_sources.insert(source_id);drawn_sources.insert(source_id);represented_sources.insert(source_id);count(view,detailed?"detailedFragments":"surfaceOnlyFragments");continue;}
            Color color(.52,.57,.59);auto emission=thermal_emission(number(piece,"temperatureK",285),.6);if(effects&&emission.visible){color=color.lerp(Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2])),float(emission.intensity));glow(batch,at,float(std::clamp(pixels*1.4,2.,40.)),Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*.4*opacity)));}color.a*=opacity;auto triangles=Geometry2D::get_singleton()->triangulate_polygon(polygon);for(int i=0;i+2<triangles.size();i+=3)batch.triangle(polygon[triangles[i]],polygon[triangles[i+1]],polygon[triangles[i+2]],color,color,color);++rendered;count(view,"solidFragments");count(view,"plainPhysicalFragments");drawn_sources.insert(source_id);represented_sources.insert(source_id);}
        else if(flag(piece,"destroyed")){if(!particles||number(piece,"age")>1.8||remaining(view)<=0)continue;auto current=state_from_json(state);auto project=[&](State birth){return center+Vector2(float((birth.x-base.x)*1000*scale),float(-(birth.y-base.y)*1000*scale));};for(const auto& site:piece.value("cppImpactSites",Json::array())){if(remaining(view)<=0)break;impact_cloud(batch,site,current,time,scale,hash(text(piece,"id"))^uint32_t(number(site,"timeS")*1000003),project,"breakupParticles",impact_material(*catalog,piece,catalog->definition(piece)));}}
        else{auto part=piece;part["x"]=part["y"]=part["angle"]=0;part["attached"]=true;draw_ship(view,Json::array({part}),at,scale,number(state,"theta"),false);++rendered;}
    }
    view->effect_counts["materialFragmentSources"]=material_sources.size();view->effect_counts["drawnPhysicalFragmentSources"]=drawn_sources.size();view->effect_counts["representedPhysicalFragmentSources"]=represented_sources.size();
    const Json* source_fixture=nullptr;
    if(sim&&sim->settings.contains("fragmentBenchmark"))source_fixture=&sim->settings.at("fragmentBenchmark");
    else if(hull_coverage)source_fixture=&sim->settings.at("hullFragmentBenchmark");
    if(source_fixture){
        const auto& fixture=*source_fixture;
        for(const auto& kind:{std::make_pair("primaryIds","Primary"),std::make_pair("receiverIds","Secondary")}){
            auto ids=fixture.find(kind.first);size_t drawn=0,represented=0;
            if(ids!=fixture.end()&&ids->is_object()){for(const auto& id:drawn_sources)drawn+=ids->contains(id);for(const auto& id:represented_sources)represented+=ids->contains(id);}
            view->effect_counts[std::string("drawn")+kind.second+"FragmentSources"]=drawn;view->effect_counts[std::string("represented")+kind.second+"FragmentSources"]=represented;
        }
    }
    if(hull_coverage){
        size_t represented=0,proven_void=0,accounted=0,fully_destroyed=0;Json missing=Json::array();
        for(const auto& id:hull_coverage->eligible){const bool drawn=represented_sources.count(id)!=0,proven=hull_coverage->proven_void.count(id)!=0;represented+=drawn;proven_void+=proven;accounted+=drawn||proven;if(!drawn&&!proven&&missing.size()<16)missing.push_back(id);}
        for(const auto& id:hull_coverage->all)fully_destroyed+=hull_coverage->live.count(id)==0;
        view->effect_counts["hullFragmentSourceCoverage"]={{"allSources",hull_coverage->all.size()},{"liveSources",hull_coverage->live.size()},{"eligibleSources",hull_coverage->eligible.size()},{"representedSources",represented},{"provenVoidSources",proven_void},{"representedOrProvenVoidSources",accounted},{"unaccountedSources",hull_coverage->eligible.size()-accounted},{"fullyDestroyedSources",fully_destroyed},{"unaccountedSourceIds",missing}};
    }
    uint64_t key_builds=0,key_hits=0;size_t key_bytes=0;for(const auto& source:fragment_sources){const auto& key=source.second->mesh_key;key_builds+=key.builds;key_hits+=key.hits;key_bytes+=key.before_clip.capacity()+key.after_clip.capacity();}
    view->effect_counts["fragmentMeshKeys"]={{"builds",key_builds},{"hits",key_hits},{"reservedBytes",key_bytes},{"perSourceLimitBytes",FragmentMeshKeyCache::max_static_bytes}};
    view->effect_counts["renderedDebrisRecords"]=rendered;view->effect_counts["fragmentDrawBudgetDropped"]=0;view->effect_counts["fragmentSourceCache"]={{"entries",fragment_sources.size()},{"entryLimit",fragment_source_limit},{"reservedEstimateBytes",fragment_source_bytes},{"peakReservedEstimateBytes",fragment_source_peak_bytes},{"budgetBytes",fragment_source_budget},{"builds",fragment_source_builds},{"hits",fragment_source_hits},{"immutableBankHits",fragment_source_bank_hits},{"deepSourceChecks",fragment_source_deep_checks},{"bankRebindings",fragment_source_bank_rebindings},{"scope","shared-parent-artwork"}};
    batch.submit();view->effect_counts["activeParticles"]=view->effect_particle_count;view->effect_counts["cachedImpactClouds"]=ejecta_cache.size();view->effect_counts["laserContactCache"]=laser_history.count(view->get_instance_id())?laser_history[view->get_instance_id()].contacts.size():0;set_meta("effects_stats",String::utf8(view->effect_counts.dump().c_str()));
}
}
