#include "tank_surface_shader.hpp"
#include "core/tank_materials.hpp"
#include "core/damage_effects.hpp"
#include "armor_surface_materials.hpp"
#include "battery_visuals.hpp"
#include "ciws_visuals.hpp"
#include "laser_visuals.hpp"
#include "kkv_visuals.hpp"
#include "infrared_visuals.hpp"
#include "fusion_visuals.hpp"
#include "authored_plume_shader.hpp"
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/vector2.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace godot {
namespace {
using namespace moonflight;
const std::string& surface_code(){static const std::string value=[] {
    // Keep every MSVC raw token below 12KB; append once without changing GLSL.
    std::string code;code.reserve(47722);
    code.append(R"TANK0(shader_type canvas_item;
render_mode unshaded;
uniform vec2 tank_size = vec2(2.0,1.0);
uniform int tank_finish = 0;
uniform bool tank_capsule = true;
uniform float tank_brightness = 1.0;
uniform float tank_ppm = 100.0;
uniform bool tank_tagged = false;
uniform float mf_pattern_density = 0.5;
uniform float mf_roughness_scale = 1.0;
// Explicit UI-only optical descriptors, indexed in live catalog order.
uniform vec4 armor_base[99];
uniform vec4 armor_detail[99];
// Constant spectral lookup. Each engine's temperatures arrive in its draw
// modulation, never in a shared mutable per-engine uniform.
uniform vec4 mf_engine_blackbody[128];
varying vec2 frame_optical;
varying vec2 tank_dimensions;
varying vec4 mf_paint;
)TANK0");
    code.append("#define MF_AUTHORED_PLUME\n"+authored_plume_shader_code());
    code.append(R"TANK0A(void vertex(){
    frame_optical=CUSTOM0.xy;tank_dimensions=CUSTOM0.zw;
    // A decal needs the untinted texture sample after cylindrical reprojection.
    // Save draw modulation before the canvas multiplies COLOR by TEXTURE.
    mf_paint=vec4(0.0);
    if(CUSTOM1.w< -1.5)mf_paint=vec4(CUSTOM1.xy,COLOR.r,COLOR.a);
#ifdef MF_AUTHORED_PLUME
    if(UV.x<=-9000.5&&CUSTOM1.w>= -1.5){
        mf_authored_level=clamp(COLOR.r,0.0,1.0);
        mf_authored_rgba=CUSTOM1;
        VERTEX=mf_authored_plume_point(VERTEX,CUSTOM0,UV.y,mf_authored_level);
    }
#endif
}
const float TK_PI=3.141592653589793;

float tk_hash(ivec2 c,int seed) {
    uint bits=uint(c.x)*uint(374761393)^uint(c.y)*uint(668265263)^uint(seed)*uint(1274126177);
    bits=(bits^(bits>>uint(13)))*uint(1274126177);
    return float(bits^(bits>>uint(16)))/4294967295.0;
}
// Quintic value noise and its analytic local gradient. No tiled coordinate wrap.
vec3 tk_noise(vec2 p,int seed) {
    ivec2 cell=ivec2(floor(p));vec2 f=fract(p);
    vec2 u=f*f*f*(f*(f*6.0-15.0)+10.0);
    vec2 du=30.0*f*f*(f-1.0)*(f-1.0);
    float a=tk_hash(cell,seed),b=tk_hash(cell+ivec2(1,0),seed);
    float c=tk_hash(cell+ivec2(0,1),seed),d=tk_hash(cell+ivec2(1,1),seed);
    return vec3(mix(mix(a,b,u.x),mix(c,d,u.x),u.y),
                mix(b-a,d-c,u.y)*du.x,mix(c-a,d-b,u.x)*du.y);
}
float tk_resolved(float frequency,float pixel_width) {
    return 1.0-smoothstep(0.30,1.25,frequency*pixel_width);
}
vec2 tk_rot(vec2 p,float a) {float c=cos(a),s=sin(a);return vec2(c*p.x-s*p.y,s*p.x+c*p.y);}
vec3 tk_sample(vec2 p,float frequency,int seed,float width) {
    vec3 n=tk_noise(p*frequency,seed);
    float visible=tk_resolved(frequency,width);
    return vec3(mix(0.5,n.x,visible),n.yz*frequency*visible);
}
// A pressed sheet bends along creases between nearly planar facets. Random
// diagonal choices and several independently rotated scales avoid a visible
// regular triangle grid, while the analytic slope remains sharp at every zoom.
vec4 tk_facets(vec2 p,float frequency,int seed,float width) {
    p*=frequency;ivec2 cell=ivec2(floor(p));vec2 f=fract(p);
    float a=tk_hash(cell,seed),b=tk_hash(cell+ivec2(1,0),seed);
    float c=tk_hash(cell+ivec2(0,1),seed),d=tk_hash(cell+ivec2(1,1),seed);
    float height=0.0,diagonal=0.0;vec2 slope=vec2(0.0);
    if(tk_hash(cell,seed+5)<0.5) {
        diagonal=abs(f.x-f.y);
        if(f.x>f.y){height=a+(b-a)*f.x+(d-b)*f.y;slope=vec2(b-a,d-b);}
        else {height=a+(d-c)*f.x+(c-a)*f.y;slope=vec2(d-c,c-a);}
    } else {
        diagonal=abs(f.x+f.y-1.0);
        if(f.x+f.y<1.0){height=a+(b-a)*f.x+(c-a)*f.y;slope=vec2(b-a,c-a);}
        else {height=d+(c-d)*(1.0-f.x)+(b-d)*(1.0-f.y);slope=vec2(d-c,d-b);}
    }
    float visible=tk_resolved(frequency,width);
    float edge=min(min(min(f.x,1.0-f.x),min(f.y,1.0-f.y)),diagonal);
    return vec4(mix(0.5,height,visible),slope*frequency*visible,edge);
}
float tk_box(vec2 p,vec2 half_size,float radius,float blur) {
    vec2 d=abs(p)-half_size+vec2(radius);
    float distance=length(max(d,vec2(0.0)))+min(max(d.x,d.y),0.0)-radius;
    return 1.0-smoothstep(-blur,blur,distance);
}
// Long rectangular studio emitters reproduce the source renders' broad bright
// center, neutral dark sidewalls and curved, darker end caps. Roughness broadens
// the reflected emitter rather than washing out the underlying microgeometry.
vec3 tk_environment(vec3 normal,float roughness) {
    // Angular coordinates stay continuous over the domed ends. Dividing a
    // reflected ray by r.z introduces a false bright/dark step at grazing.
    vec2 at=2.0*vec2(atan(normal.x,max(0.001,normal.z)),atan(normal.y,max(0.001,normal.z)));
    // An area emitter convolved with a rough specular lobe has no hard border.
    // A signed-distance rectangle here looked like a luminous panel embedded in
    // the tank; the smooth angular profile retains the source's long softbox.
    vec2 spread=vec2(1.48+roughness*0.75,0.32+roughness*0.65);
    vec2 q=(at-vec2(-0.06,0.05))/spread;
    float key=exp(-pow(abs(q.x),4.0)-q.y*q.y);
    float fill=exp(-at.y*at.y*0.22-at.x*at.x*0.045);
    return vec3(0.008)+vec3(3.4)*key+vec3(0.012)*fill;
}
vec3 tk_tone(vec3 radiance) {
    // Display-referred soft shoulder keeps foil highlights pale rather than
    // clipping every fold to the same white or saturated yellow.
    return pow(clamp(vec3(1.0)-exp(-max(radiance,vec3(0.0))*1.65),vec3(0.0),vec3(1.0)),vec3(0.454545));
}
vec3 tk_finish(int finish,vec3 normal,vec3 tangent_x,vec3 tangent_y,vec2 p,float pixel_width,float cap_position) {
    vec3 albedo=vec3(0.64);
    vec3 reflectance=vec3(0.042);
    float roughness=0.40,metallic=0.0,occlusion=1.0,coat=0.0;
    vec2 gradient=vec2(0.0);
    float detail_color=1.0;

    if(finish==0||finish==1) {
        // Painted tanks have orange-peel microrelief, not a smooth color ramp.
        albedo=finish==0?vec3(0.69,0.69,0.675):vec3(0.46,0.185,0.009);
        if(finish==1)reflectance=vec3(0.030);
        roughness=finish==0?0.44:0.49;
        // The reference's shallow orange peel stays visible at the normal
        // editing distance. Millimetre-only noise averaged to featureless
        // plastic before the user could see the supplied paint texture.
        vec3 a=tk_sample(p,94.0,13,pixel_width),b=tk_sample(tk_rot(p,0.61),257.0,29,pixel_width);
        vec3 broad=tk_sample(tk_rot(p,-.23),23.0,31,pixel_width);
        gradient=a.yz*0.0020+tk_rot(b.yz,-0.61)*0.00030+tk_rot(broad.yz,.23)*0.00028;
        detail_color=0.96+0.08*a.x;
    }
    else if(finish==2) {
        // The reference is dark polished metal with a silver studio reflection.
        metallic=1.0;albedo=vec3(0.018);reflectance=vec3(0.105);roughness=0.34;
        vec3 a=tk_sample(p,133.0,13,pixel_width),b=tk_sample(p*vec2(0.16,1.0),510.0,48,pixel_width);
        gradient=a.yz*0.00082+b.yz*vec2(0.000018,0.000041);
        roughness+=.045*(a.x-.5);
    }
    else if(finish==3||finish==4) {
        // Multi-scale ridges perturb reflections; color alone cannot represent
        // the deep fold network in the supplied metal-foil reference.
        metallic=1.0;roughness=0.19;
        reflectance=finish==4?vec3(0.60,0.36,0.15):vec3(0.82,0.82,0.82);
        albedo=reflectance*0.008;
        vec3 warp=tk_sample(p,3.7,51,pixel_width);
        vec2 q=p+vec2(warp.x-0.5,tk_noise(p*3.7+vec2(9.2,4.4),53).x-0.5)*0.085;
        // A visible pressed fold spans several centimetres on the 2.5 m
        // reference vessel. Independent rotated, warped levels preserve the
        // broad bent planes, medium crumples and tiny crease shoulders.
        // The previous 29/79/191 levels made only subpixel glitter at normal zoom.
        vec4 a=tk_facets(tk_rot(q,.19),11.7,61,pixel_width),b=tk_facets(tk_rot(q,0.71),32.3,63,pixel_width);
        vec4 c=tk_facets(tk_rot(q,-0.43),93.1,67,pixel_width);
        vec3 fine=tk_sample(tk_rot(q,0.31),379.0,71,pixel_width);
        gradient=tk_rot(a.yz,-.19)*0.031+tk_rot(b.yz,-0.71)*0.0065;
        gradient+=tk_rot(c.yz,0.43)*0.0012+tk_rot(fine.yz,-0.31)*0.00012;
        // Tight secondary folds cut across the broad pressed planes; their
        // limited contribution cannot turn the whole sheet into hammered metal.
        vec3 crease=tk_sample(q,37.0,75,pixel_width);
        gradient+=sign(crease.x-0.5)*crease.yz*0.0045;
        float fold_shadow=(1.0-smoothstep(0.006,0.045,a.w))*0.13*tk_resolved(11.7,pixel_width);
        occlusion=clamp(0.94+0.06*a.x-fold_shadow,0.72,1.0);
        roughness=0.25+0.10*b.x;
    }
    )TANK0A");
    code.append(R"TANK0A(else if(finish==5) {
        // Flat 2/2 twill tows with many parallel filaments and a thin resin coat.
        // Tiny filaments converge to their average below pixel size; they do not
        // turn into a moire pattern or a coarse basket-weave normal map.
        // About 50--70 tows cross the visible half circumference of the
        // supplied 2.5 m reference body. Use this physical pitch for tanks,
        // crew and armor, rather than a finer pattern that vanishes to grey.
        vec2 weave=p/0.058;
        vec2 cell=floor(weave),f=fract(weave);
        float over=step(2.0,mod(cell.x+cell.y,4.0));
        float across=mix(f.y,f.x,over),along=mix(f.x,f.y,over);
        float edge=min(across,1.0-across);
        // Differentiate the unwrapped coordinates. Derivatives of fract(across)
        // jump at tow seams and wrongly blur neighbouring resolved filaments.
        vec2 weave_width=abs(dFdx(weave))+abs(dFdy(weave));
        float across_width=max(mix(weave_width.y,weave_width.x,over),0.00001);
        float along_width=max(mix(weave_width.x,weave_width.y,over),0.00001);
        float aa=max(across_width,0.0001);
        float tow=smoothstep(0.004-aa*0.1,0.027+aa*0.1,edge);
        float round_tow=sin(across*TK_PI);
        float filament_frequency=14.0;
        float filament_visibility=tk_resolved(filament_frequency,across_width);
        float filaments=0.90+0.10*sin(across*TK_PI*2.0*filament_frequency+tk_hash(ivec2(cell),81)*2.0)*filament_visibility;
        float weave_visibility=tk_resolved(1.0,max(length(dFdx(weave)),length(dFdy(weave))));
        float directional=mix(0.035,0.98,over);
        float fiber=tow*(0.95+0.05*round_tow)*filaments;
        fiber=mix(0.65,fiber,weave_visibility);
        albedo=vec3(0.004)*mix(0.65,1.2,fiber);
        reflectance=vec3(mix(0.048,0.22,directional)*fiber*0.60);
        roughness=mix(0.43,0.24,over);coat=0.007;
        gradient=mix(vec2(0.0,cos(across*TK_PI)),vec2(cos(across*TK_PI),0.0),over)*0.013*weave_visibility;
        occlusion=mix(1.0,0.82+0.18*tow,weave_visibility);
        // A weak anisotropic streak spans the tow without turning every strand
        // into a bulbous raised plastic strip.
        reflectance*=0.93+0.07*cos(along*TK_PI*2.0)*tk_resolved(1.0,along_width);
    }
    else if(finish==6) {
        // Fine ceramic pebbles are a normal/roughness variation, never camouflage.
        albedo=vec3(0.021,0.022,0.023);reflectance=vec3(0.14);roughness=0.43;
        vec3 a=tk_sample(p,112.0,101,pixel_width),b=tk_sample(tk_rot(p,0.72),313.0,103,pixel_width);
        gradient=a.yz*0.00255+tk_rot(b.yz,-0.72)*0.00043;
        roughness+=.07*(a.x-.5);detail_color=0.92+0.16*a.x;
    }
    else if(finish==7) {
        // Closely spaced extruded ribs run along the tank axis. A narrow groove
        // wall catches a silver edge while its opposite wall falls into shadow.
        metallic=1.0;reflectance=vec3(0.43);albedo=vec3(0.012);roughness=0.28;
        vec3 irregular=tk_sample(p*vec2(1.0,0.18),52.0,113,pixel_width);
        // Roughly fifty axial grooves on the visible half circumference;
        // narrow dark roots and opposite bright shoulders remain distinct.
        float ribs=p.y/0.072+irregular.x*0.060;
        float rib_visibility=tk_resolved(1.0,max(fwidth(ribs),0.00001));
        float rib=fract(ribs),side_distance=min(rib,1.0-rib);
        float left_wall=smoothstep(0.055,0.12,rib)-smoothstep(0.12,0.21,rib);
        float right_wall=smoothstep(0.79,0.88,rib)-smoothstep(0.88,0.945,rib);
        gradient=vec2(irregular.y*0.000035,(left_wall-right_wall)*0.62)*rib_visibility;
        float groove=(1.0-smoothstep(0.065,0.17,side_distance))*rib_visibility;
        occlusion=mix(1.0,0.035,groove);
        reflectance*=0.62+0.28*(1.0-groove);
        vec3 scratches=tk_sample(p*vec2(0.09,1.0),800.0,117,pixel_width);
        gradient+=scratches.yz*vec2(0.000002,0.000025);
        detail_color=0.985+0.03*scratches.x;
    }
    else {
        // Dense polyethylene has a restrained, fine, meandering molding grain.
        albedo=vec3(0.002);reflectance=vec3(0.064);roughness=0.55;
        vec3 warp=tk_sample(p*vec2(1.0,0.22),31.0,131,pixel_width);
        vec3 fine=tk_sample(p*vec2(.72,1.0),119.0,137,pixel_width);
        float phase=p.y*143.0+warp.x*1.05+(fine.x-.5)*.17;
        float visible=tk_resolved(1.0,max(fwidth(phase),.00001));
        gradient=(vec2(warp.y*0.00018,cos(phase*TK_PI*2.0)*0.092)+fine.yz*.000085)*visible;
        detail_color=0.965+0.07*warp.x;
    }
    // At a close viewing distance, expose manufacturing microstructure rather
    // than enlarging the last millimetre-scale sample. The footprint cutoff
    // avoids both subpixel sparkle and unnecessary far-view hash evaluations.
    if(pixel_width<0.00045) {
        if(finish==2||finish==7) {
            vec3 abrasion=tk_sample(p*vec2(0.025,1.0),2200.0,151,pixel_width);
            gradient+=abrasion.yz*vec2(0.00000045,0.000009);
            roughness+=(abrasion.x-0.5)*0.028;
            // Directional tool scratches have narrow shoulders, unlike a
            // magnified smooth noise field. Filter their unwrapped phase.
            float machining=p.y/0.00055+tk_noise(p*vec2(31.0,2.0),153).x*0.16;
            float machining_width=max(fwidth(machining),0.00001);
            float machining_visible=tk_resolved(1.0,machining_width);
            float groove=1.0-smoothstep(0.08-machining_width*.5,0.08+machining_width*.5,abs(fract(machining)-.5));
            float lip=1.0-smoothstep(0.045-machining_width*.5,0.045+machining_width*.5,abs(fract(machining+.16)-.5));
            reflectance*=1.0+(-groove*.065+lip*.035)*machining_visible;
        } else if(finish==3||finish==4) {
            vec3 wrinkles=tk_sample(tk_rot(p,0.27),1450.0,157,pixel_width);
            gradient+=tk_rot(wrinkles.yz,-0.27)*0.000030;
        } else if(finish==5) {
            vec3 resin=tk_sample(p,1900.0,163,pixel_width);
            roughness+=(resin.x-0.5)*0.018;
            gradient+=resin.yz*0.0000022;
        } else {
            vec3 micro=tk_sample(p,1600.0,167,pixel_width);
            gradient+=micro.yz*(finish==6?0.000014:0.000007);
        }
    }
    gradient=clamp(gradient,vec2(-2.8),vec2(2.8));
    vec3 surface_normal=normalize(normal-tangent_x*gradient.x-tangent_y*gradient.y);
    vec3 light=normalize(vec3(-0.10,0.0,1.0));
    float diffuse=max(dot(surface_normal,light),0.0);
    float ambient=0.025+0.04*normal.z;
    if(finish==0){diffuse=pow(diffuse,4.0);ambient=0.09;}
    if(finish==1)ambient=0.015;
    roughness=clamp(roughness*mf_roughness_scale,0.08,0.95);
    vec3 environment=tk_environment(surface_normal,roughness);
    if(finish==3||finish==4){environment=max(environment-vec3(0.008),vec3(0.0));environment+=finish==4?vec3(0.035,0.020,0.00005):vec3(0.035);environment*=0.60;}
    float fresnel=pow(1.0-max(normal.z,0.0),5.0);
    vec3 f0=mix(reflectance,vec3(0.42),fresnel*0.38);
    vec3 radiance=albedo*detail_color*(ambient+diffuse*0.93)*(1.0-metallic*0.91);
    radiance+=environment*f0*occlusion;
    if(finish==0)radiance*=2.0;
    if(coat>0.0)radiance+=tk_environment(normal,0.20)*coat;
    // Axial end caps remain shaded even where the front-facing barrel receives
    // the studio emitter. The material's microstructure remains continuous.
    radiance*=mix(1.0,0.68,smoothstep(0.10,0.98,cap_position));
    return tk_tone(radiance);
}
// Armor uses a cylinder barrel and independent planar end ports. No capsule
// cap deformation or tank strengthening ribs are copied onto the armor shell.
)TANK0A");
    code.append(R"TANKHARD(// Analytic construction hardware. All distances below are physical metres,
// except reactor fittings, which use their unchanged source-reference units.
// Derivative LOD removes the work before subpixel fittings can shimmer.
float vd_stroke(float distance,float radius,float aa) {
    return 1.0-smoothstep(max(0.0,radius-aa),radius+aa,abs(distance));
}
float vd_box(vec2 p,vec2 half_size,float corner,float aa) {
    vec2 q=abs(p)-half_size+vec2(corner);
    float d=length(max(q,vec2(0.0)))+min(max(q.x,q.y),0.0)-corner;
    return 1.0-smoothstep(-aa,aa,d);
}
vec3 vd_fastener(vec3 color,vec2 p,vec2 center,float radius,float pixel) {
    vec2 q=p-center;float aa=max(pixel*.65,radius*.018);
    float washer=vd_stroke(length(q),radius*1.48,aa);
    color=mix(color,vec3(.105,.118,.128),washer*.91);
    vec2 a=abs(q);float hexagon=max(a.y,dot(a,vec2(.8660254,.5)))-radius*.8660254;
    float head=1.0-smoothstep(-aa,aa,hexagon);
    float bevel=clamp((radius*.86-max(a.y,dot(a,vec2(.8660254,.5))))/max(radius*.16,aa),0.0,1.0);
    vec3 steel=mix(vec3(.29,.325,.35),vec3(.63,.67,.69),bevel)*(.89+.11*clamp(q.y/radius,-1.0,1.0));
    color=mix(color,steel,head);
    float slot=vd_box(q,vec2(radius*.49,radius*.11),radius*.045,aa);
    return mix(color,vec3(.10,.12,.13),slot*head*.78);
}
vec3 vd_hatch(vec3 color,vec2 p,vec2 center,vec2 half_size,float pixel) {
    vec2 q=p-center;float small=min(half_size.x,half_size.y),aa=max(pixel*.65,small*.004);
    float corner=small*.30,rim=small*.10;
    float outer=vd_box(q,half_size,corner,aa),inner=vd_box(q,half_size-vec2(rim),max(0.0,corner-rim),aa);
    vec3 panel=mix(color*.87+vec3(.025),vec3(.36,.39,.41),.38);
    color=mix(color,vec3(.16,.19,.21),outer);
    color=mix(color,panel,inner);
    float upper=vd_box(q-vec2(0.0,half_size.y-rim*.55),vec2(half_size.x-corner,rim*.17),rim*.10,aa);
    color=mix(color,vec3(.61,.65,.67),upper*.72);
    // Recessed handle and its two fixed mounting bosses, with no status light.
    float handle=vd_box(q-vec2(half_size.x*.38,0.0),vec2(rim*.40,half_size.y*.21),rim*.25,aa);
    color=mix(color,vec3(.11,.13,.14),handle*.92);
    if(pixel<small*.13) {
        // The four disjoint fasteners are a reflected 2x2 array. Select the
        // nearest centre analytically instead of making ANGLE inline four
        // complete copies of the hex-head / washer / screw-slot program.
        vec2 sign_pair=mix(vec2(-1.0),vec2(1.0),step(vec2(0.0),q));
        color=vd_fastener(color,p,center+sign_pair*(half_size-vec2(rim*1.38)),small*.065,pixel);
    }
    return color;
}
// A crew pressure hatch has its own solid metal, never the vessel finish.
// Only the antialiased boundary blends; resolved interior samples are opaque.
vec3 vd_pressure_hatch(vec3 color,vec2 p,vec2 center,vec2 half_size,float pixel) {
    vec2 q=p-center;float small=min(half_size.x,half_size.y),aa=max(pixel*.65,small*.0025);
    float rim=small*.11,corner=small*.28;
    float outer=vd_box(q,half_size,corner,aa);
    float gasket=vd_box(q,half_size-vec2(rim*.72),max(.0,corner-rim*.72),aa);
    float plate=vd_box(q,half_size-vec2(rim*1.03),max(.0,corner-rim*1.03),aa);
    float light=clamp(.58+q.y/max(.001,half_size.y)*.12,.38,.77);
    color=mix(color,vec3(light*.94,light*.98,light),outer);
    color=mix(color,vec3(.055,.064,.069),gasket);
    vec3 grain=tk_sample(q*vec2(.10,1.0),410.0,159,pixel);
    float face=.44+.075*exp(-pow((q.y/half_size.y-.10)/.73,2.0))+(grain.x-.5)*.016;
    color=mix(color,vec3(face*.95,face*.985,face),plate);
    // Raised shoulder, restrained brushed sheet and a continuous pressure seal.
    float lip=vd_box(q-vec2(0.0,half_size.y-rim*.5),vec2(half_size.x-corner,rim*.16),rim*.08,aa);
    color=mix(color,vec3(.69,.72,.73),lip*outer);
    vec2 hq=q-vec2(half_size.x*.24,0.0);
    float recess=vd_box(hq,vec2(rim*.68,half_size.y*.25),rim*.25,aa);
    color=mix(color,vec3(.045,.052,.056),recess*plate);
    float handle=vd_box(hq-vec2(rim*.19,0.0),vec2(rim*.26,half_size.y*.19),rim*.23,aa);
    color=mix(color,vec3(.54,.58,.60),handle*plate);
    // Two visible hinges share the real door edge; pins and both mounting leaves
    // meet without floating round caps or detached decorative blocks.
    float side_y=q.y<0.0?-1.0:1.0;
    vec2 hinge=q-vec2(-half_size.x+rim*.05,side_y*half_size.y*.55);
    float leaf=vd_box(hinge,vec2(rim*1.10,rim*.80),rim*.14,aa);
    color=mix(color,vec3(.27,.31,.33),leaf);
    float pin=vd_box(hinge,vec2(rim*.32,rim*1.06),rim*.26,aa);
    float cylinder=sqrt(max(.0,1.0-pow(clamp(hinge.x/(rim*.32),-1.0,1.0),2.0)));
    color=mix(color,vec3(.17)+vec3(.52)*cylinder,pin);
    // Two captive over-centre dogs span the opposite rim and seat on its frame.
    vec2 dog=q-vec2(half_size.x-rim*.30,side_y*half_size.y*.57);
    float dog_mask=vd_box(dog,vec2(rim*1.02,rim*.35),rim*.16,aa);
    color=mix(color,vec3(.62,.65,.66),dog_mask);
    if(pixel<small*.10) {
        vec2 signs=mix(vec2(-1.0),vec2(1.0),step(vec2(0.0),q));
        color=vd_fastener(color,p,center+signs*(half_size-vec2(rim*1.50)),small*.045,pixel);
        color=vd_fastener(color,dog,vec2(rim*.25,0.0),rim*.24,pixel);
    }
    return color;
}
// Rocket-stage detailing: two restrained end rings and a single straight feed
// line. The original finish remains visible; nothing converges across the caps.
vec3 vd_tank_ring(vec3 color,vec2 p,float ring_x,float height,float pixel) {
    float half_width=clamp(height*.010,.014,.032),aa=max(pixel*.65,.00010);
    float x=abs(p.x)-ring_x,across=clamp(p.y/(height*.5),-.999,.999);
    float facing=sqrt(max(.0,1.0-across*across));
    float light=.12+.57*exp(-pow(across/.60,2.0))+.06*facing;
    float band=vd_box(vec2(x,p.y),vec2(half_width,height*.491),half_width*.12,aa);
    color=mix(color,vec3(light*.94,light*.98,light),band);
    // Machined flange lips and short axial stiffeners sit beside the bulkhead.
    float lip=vd_stroke(abs(x)-half_width*.78,clamp(half_width*.11,.0015,.0035),aa);
    color=mix(color,vec3(.72,.75,.76)*(.32+.68*facing),lip*band);
    float rib_zone=vd_box(vec2(x+half_width*1.65,p.y),vec2(half_width*.65,height*.475),.0,aa);
    float pitch=clamp(height*.055,.055,.18);
    float rib=vd_stroke((fract(p.y/pitch+.5)-.5)*pitch,half_width*.12,aa);
    color=mix(color,vec3(.38,.42,.44)*(.45+.55*facing),rib_zone*rib);
    if(pixel<half_width*.60) {
        float row=clamp(round(p.y/(height*.135)),-3.0,3.0)*height*.135;
        color=vd_fastener(color,vec2(x,p.y),vec2(0.0,row),half_width*.24,pixel);
    }
    return color;
}
vec3 vd_straight_feed(vec3 color,vec2 p,float half_length,float height,int finish,float pixel) {
    float radius=clamp(height*.0065,.008,.025),lane=height*.18,aa=max(pixel*.65,radius*.035);
    if(pixel>radius*2.6)return color;
    float across=p.y-lane;
    float distance=length(vec2(across,max(.0,abs(p.x)-half_length)));
    float mask=1.0-smoothstep(radius-aa,radius+aa,distance);
    float normal=clamp(across/radius,-1.0,1.0);
    float key=exp(-pow((normal-.17)/.43,2.0));
    vec3 metal=vec3(.16,.18,.19)+vec3(.53,.54,.55)*key;
    if(finish==8)metal=vec3(.055,.065,.072)+vec3(.18)*key;
    color=mix(color,metal,mask);
    // Three support clamps and two real terminal unions attach to the rings.
    float pitch=max(.04,half_length*.55);
    float clamp_x=clamp(round(p.x/pitch),-1.0,1.0)*pitch;
    vec2 clamp_q=p-vec2(clamp_x,lane);
    float clamp_mask=vd_box(clamp_q,vec2(radius*.45,radius*1.40),radius*.15,aa);
    color=mix(color,vec3(.43,.47,.49),clamp_mask);
    vec2 coupling=vec2(abs(p.x)-half_length,across);
    float union_mask=vd_box(coupling,vec2(radius*1.35,radius*1.90),radius*.25,aa);
    float sleeve=vd_box(coupling,vec2(radius*.55,radius*2.10),radius*.12,aa);
    color=mix(color,vec3(.25,.28,.30),union_mask);
    color=mix(color,vec3(.62,.65,.66),sleeve);
    if(pixel<radius*.60)color=vd_fastener(color,clamp_q,vec2(0.0,(clamp_q.y<0.0?-1.0:1.0)*radius*1.75),radius*.25,pixel);
    return color;
}
vec3 vd_tank_services(vec3 color,vec2 local,float width,float height,float cap,int finish,float pixel) {
    float ring_x=max(.03,width*.5-max(cap,height*.08));
    if(pixel<height*.045)color=vd_tank_ring(color,local,ring_x,height,pixel);
    return vd_straight_feed(color,local,ring_x,height,finish,pixel);
}
vec3 vd_vessel_fittings(vec3 color,vec2 local,float width,float height,float cap,float pixel,bool crew,int finish) {
    float radius=height*.5,straight=max(.008,width*.5-cap);
    if(pixel<.045) {
        vec3 before=color;float visible=1.0-smoothstep(.018,.045,pixel),aa=max(pixel*.65,.00008);
        // Welds and a small identification strip belong to both vessel families.
        float girth=vd_stroke(abs(local.x)-straight,.0022,aa);
        float lip=vd_stroke(abs(local.x)-straight-.0042,.0010,aa);
        color=mix(color,color*.46,girth*.78);color=mix(color,color*.78+vec3(.14),lip*.48);
        float barrel=1.0-smoothstep(straight-.012,straight+.004,abs(local.x));
        float longitudinal=vd_stroke(local.y-radius*.43,.0018,aa)*barrel;
        color=mix(color,color*.58,longitudinal*.65);
        vec2 id_at=vec2(straight*.38,-radius*.18),id_half=vec2(min(.15,straight*.18),min(.055,radius*.08));
        float plate=vd_box(local-id_at,id_half,min(id_half.y*.2,.006),aa)*barrel;
        color=mix(color,vec3(.28,.31,.32),plate*.73);
        if(pixel<.009) {
            vec2 mark=local-id_at;float strokes=vd_stroke((fract(mark.x/.023+.5)-.5)*.023,.002,aa);
            color=mix(color,vec3(.68,.70,.70),strokes*plate*vd_box(mark,id_half*.70,.0,aa)*.48);
        }
        color=mix(before,color,visible);
    }
    if(crew) {
        vec2 half_size=vec2(min(.43,straight*.30),min(.46,radius*.36));
        if(min(half_size.x,half_size.y)>.035&&pixel<min(half_size.x,half_size.y)*.55)
            color=vd_pressure_hatch(color,local,vec2(0.0,-radius*.05),half_size,pixel);
    } else color=vd_tank_services(color,local,width,height,cap,finish,pixel);
    return color;
}
vec3 vd_armor_fittings(vec3 color,vec2 p,int index,float pixel) {
    if(pixel>=.045)return color;
    int kind=int(round(armor_detail[index].x));
    bool ceramic=kind==3;
    vec2 pitch=ceramic?vec2(.42,.34):vec2(1.20,.78);
    float row=floor(p.y/pitch.y+.5);
    vec2 q=vec2(p.x+mod(row,2.0)*pitch.x*.5,p.y);
    q=(fract(q/pitch+.5)-.5)*pitch;
    vec2 distance=pitch*.5-abs(q);float aa=max(pixel*.65,.00008);
    float seam=max(vd_stroke(distance.x,ceramic?.0015:.0022,aa),vd_stroke(distance.y,ceramic?.0015:.0022,aa));
    float lip=max(vd_stroke(distance.x-.0045,.0010,aa),vd_stroke(distance.y-.0045,.0010,aa));
    vec3 result=mix(color,color*.43,seam*(kind==7?.38:.73));
    result=mix(result,color*.78+vec3(.095),lip*.43);
    // Captive screws belong to the plate support, not the grain; carbon and
    // ceramic retain their actual shared material underneath these fittings.
    if(pixel<.012&&kind!=7&&kind!=9&&kind!=12) {
        vec2 bolt_center=sign(q)*(pitch*.5-vec2(.035));
        result=vd_fastener(result,q,bolt_center,ceramic?.0055:.008,pixel);
    }
    return mix(color,result,1.0-smoothstep(.018,.045,pixel));
}
)TANKHARD");
    code.append(R"TANK1(vec3 am_finish(int index,vec3 normal,vec3 tx,vec3 ty,vec2 p,float pixel,vec3 shared_finish) {
    vec4 base=armor_base[index],detail=armor_detail[index];
    int kind=int(round(detail.x));float rough=clamp(base.a*mf_roughness_scale,.08,.97);
    vec2 grain_p=p*max(.01,detail.y)*sqrt(max(.001,mf_pattern_density)*2.0);
    int reference_finish=int(round(detail.w))-1;
    if(reference_finish>=0) {
        // SiC and pigmented HDPE use the same supplied surface as their tank
        // shells. The caller still supplies the true armor cylinder/cone
        // normals, reference angular coordinates and independent flat ports.
        return shared_finish;
    }
    if(kind==8) {
        // All carbon-fiber armor shares the supplied tank's actual 2/2 twill
        // implementation. Carbon felt keeps low tow contrast, not giant cloth.
        vec3 cloth=shared_finish;
        vec3 felt=tk_tone(vec3(.011,.014,.016)*(.32+.68*max(normal.z,0.0))+tk_environment(normal,.86)*.038);
        return mix(felt,cloth,clamp(detail.z,0.0,1.0));
    }
    vec3 n1=tk_sample(grain_p,133.0,613,pixel*max(.01,detail.y));
    vec3 n2=tk_sample(grain_p*vec2(.045,1.0),517.0,617,pixel*max(.01,detail.y));
    float texture=.98+.04*n1.x;vec2 slope=n1.yz*.00031;
    float metal=kind<=2?1.0:0.0;
    if(kind<=2){slope+=n2.yz*vec2(.000009,.000045);texture=.98+.04*n2.x;rough+=.035*(n1.x-.5);}
    else if(kind==3){slope*=2.3;texture=.94+.12*n1.x;}
    else if(kind==4){slope*=.65;texture=.985+.025*n1.x;}
    else if(kind==5||kind==10){
        vec2 turns=grain_p/vec2(.0014,.0011);float visibility=tk_resolved(1.0,max(fwidth(turns.x),fwidth(turns.y)));
        vec2 filaments=sin(turns*TK_PI*2.0);texture=1.0+.055*filaments.x*filaments.y*visibility;
        slope+=vec2(filaments.x,-filaments.y)*.11*visibility;
    }else if(kind==6||kind==11){
        vec3 strata=tk_sample(grain_p*vec2(.08,1.0),360.0,631,pixel*max(.01,detail.y));
        texture=.9+.16*strata.x;slope+=strata.yz*vec2(.000004,.000075);
    }else if(kind==7){texture=.82+.30*n1.x;slope*=5.0;}
    else if(kind==9){texture=.88+.21*n1.x;slope*=3.0;}
    else if(kind==12){
        vec3 warp=tk_sample(grain_p*vec2(.025,.22),26.0,641,pixel*max(.01,detail.y));
        float phase=grain_p.y*430.0+warp.x*4.0,visible=tk_resolved(430.0,pixel);
        texture=.86+.15*warp.x+.10*sin(phase*TK_PI*2.0)*visible;slope+=vec2(0.0,.05*cos(phase*TK_PI*2.0)*visible);
    }
    vec3 surface=normalize(normal-tx*clamp(slope.x,-1.5,1.5)-ty*clamp(slope.y,-1.5,1.5));
    vec3 albedo=pow(clamp(base.rgb,vec3(.002),vec3(1.0)),vec3(2.2));
    float diffuse=max(dot(surface,normalize(vec3(-.18,.18,1.0))),0.0);
    vec3 radiance=albedo*texture*(.12+.83*diffuse)*(1.0-metal*.83);
    vec3 f0=mix(vec3(.045),albedo*.72+vec3(.05),metal);
    float fresnel=pow(1.0-max(surface.z,0.0),5.0);
    radiance+=tk_environment(surface,rough)*mix(f0,vec3(.45),fresnel*.36)*mix(1.0,.70,metal);
    // Radioactivity is not a visible-light emitter. No family adds emission.
    return tk_tone(radiance);
}
// Panel references have a fixed physical scale: one square image spans 2 m,
// matching the default leaf height. Resizing extends/crops the material instead
// of stretching its cells, fins or tube spacing. Zoom only changes sampling.
float pn_stroke(float distance,float radius,float aa) {
    return 1.0-smoothstep(max(0.0,radius-aa),radius+aa,abs(distance));
}
float pn_periodic(float coordinate,float pitch,float radius,float aa) {
    return pn_stroke((fract(coordinate/pitch+0.5)-0.5)*pitch,radius,aa);
}
// Monotone cubic interpolation of the supplied cylindrical seat's measured
// 23-pixel profile. Tangents preserve smoothness without inventing a bright rim.
float pn_seat_profile(float y) {
    float x0=0.0,x1=2.0,a=106.0,b=98.0,ma=-2.75,mb=-4.95238;
    if(y>=20.0){x0=20.0;x1=22.0;a=23.0;b=23.0;ma=0.0;mb=0.0;}
    else if(y>=16.0){x0=16.0;x1=20.0;a=28.0;b=23.0;ma=-1.764706;mb=0.0;}
    else if(y>=12.0){x0=12.0;x1=16.0;a=40.0;b=28.0;ma=-3.6;mb=-1.764706;}
    else if(y>=8.0){x0=8.0;x1=12.0;a=58.0;b=40.0;ma=-5.4;mb=-3.6;}
    else if(y>=4.0){x0=4.0;x1=8.0;a=85.0;b=58.0;ma=-6.608787;mb=-5.4;}
    else if(y>=2.0){x0=2.0;x1=4.0;a=98.0;b=85.0;ma=-4.95238;mb=-6.608787;}
    float h=x1-x0,t=clamp((y-x0)/h,0.0,1.0),t2=t*t,t3=t2*t;
    return (2.0*t3-3.0*t2+1.0)*a+(t3-2.0*t2+t)*h*ma+(-2.0*t3+3.0*t2)*b+(t3-t2)*h*mb;
}
)TANK1");
    code.append(R"TANK2(float pn_alpha(int kind,vec2 uv,vec2 size,float pixel,vec2 root_metres) {
    // Open copper/composite gaps retain exactly their cold-face coverage.
    // All other panel finishes are opaque geometry, so thermal overlays need
    // neither their 11KB surface program nor its hashes and lighting again.
    float reference_scale=kind<=6?2.0:max(min(size.x,size.y),.000001);
    pixel/=reference_scale;
    if(kind==5) {
        float strip_y=1.0-root_metres.y/reference_scale;
        return 1.0-pn_periodic(strip_y,1.0/30.0,.0011,max(pixel*.65,.000003));
    }
    if(kind==8) {
        float distance=abs(length((uv-vec2(.5))*2.0)-.73);
        float edge_aa=max(pixel/max(min(size.x,size.y)/reference_scale*.5,.00001),.0001);
        return 1.0-smoothstep(.25-edge_aa,.25+edge_aa,distance);
    }
    return 1.0;
}
vec4 pn_finish(int kind,vec2 uv,vec2 size,float pixel,vec2 root_metres) {
    float reference_scale=kind<=6?2.0:max(min(size.x,size.y),0.000001);
    vec2 reference_size=size/reference_scale;
    vec2 p=kind<=6?vec2(0.5+root_metres.x/reference_scale,1.0-root_metres.y/reference_scale):uv*reference_size;
    pixel/=reference_scale;
    float aa=max(pixel*0.65,0.000003);
    vec3 grain=tk_sample(p,310.0,211,pixel);
    vec3 fine=tk_sample(tk_rot(p,0.43),870.0,213,pixel);
    vec3 color=vec3(0.72);
    vec2 slope=vec2(0.0);
    float roughness=0.42,alpha=1.0;
    float micro=(grain.x-0.5)*0.014+(fine.x-0.5)*0.005;
    if(kind==0||kind==1) {
        // White / conductive black coating over narrow, pressed vertical fins.
        // The larger rectangular cassettes have staggered horizontal headers.
        vec2 block=vec2(0.25,0.20);
        float column=floor(p.x/block.x);
        vec2 q=vec2(p.x,p.y+mod(column,2.0)*block.y*0.5);
        float vertical=pn_periodic(q.x,block.x,0.0031,aa);
        float horizontal=pn_periodic(q.y,block.y,0.0031,aa);
        float header=max(vertical,horizontal);
        float rib_pitch=1.0/88.0;
        float freq=1.0/rib_pitch;
        float visible=tk_resolved(freq,pixel);
        float rib=fract(p.x*freq);
        float valley=pn_stroke((rib-0.5)*rib_pitch,rib_pitch*0.073,aa)*visible;
        float ridge=(0.5+0.5*cos(rib*TK_PI*2.0))*visible;
        float lip=pn_stroke((fract(rib+0.16)-0.5)*rib_pitch,rib_pitch*0.045,aa)*visible;
        float seam_shade=pn_periodic(q.x-0.0035,block.x,0.0011,aa);
        seam_shade=max(seam_shade,pn_periodic(q.y-0.0035,block.y,0.0011,aa));
        if(kind==0)color=vec3(0.76)+vec3(ridge*0.095-valley*0.30+lip*0.095+micro);
        else color=vec3(0.075)+vec3(ridge*0.026-valley*0.036+lip*0.020+micro*0.36);
        color=mix(color,kind==0?vec3(0.75):vec3(0.089),header*0.88);
        color-=vec3(seam_shade*(kind==0?0.19:0.030));
        float seam_lip=max(pn_periodic(q.x+0.0035,block.x,0.0009,aa),pn_periodic(q.y+0.0035,block.y,0.0009,aa));
        color+=vec3(seam_lip*(kind==0?0.12:0.023));
        slope=vec2(sin(rib*TK_PI*2.0)*visible*0.11,0.0)*(1.0-header);
        roughness=kind==0?0.55:0.62;
    } else if(kind==2) {
        // Fine stipple and broad neutral reflection of the polished aluminium.
        color=vec3(0.79,0.795,0.79)+vec3(micro*0.64);
        float brushed=tk_sample(p*vec2(0.14,1.0),650.0,223,pixel).x;
        color+=vec3((brushed-0.5)*0.013);
        slope=grain.yz*0.00021+fine.yz*0.000035;
        roughness=0.24;
    } else if(kind==3) {
        // Graphene microtubes are straight, closely spaced vertical channels.
        float pitch=1.0/112.0,phase=p.x/pitch;
        float visible=tk_resolved(1.0/pitch,pixel);
        float narrow=pn_periodic(p.x,pitch,0.00055,aa)*visible;
        float highlight=pn_periodic(p.x+0.0016,pitch,0.00065,aa)*visible;
        float trough=pn_periodic(p.x-0.0012,pitch,0.0014,aa)*visible;
        color=vec3(0.047)+vec3(narrow*0.085+highlight*0.055-trough*0.026+micro*0.24);
        slope=vec2(sin(phase*TK_PI*2.0)*0.075*visible,grain.z*0.000009);
        roughness=0.37;
    } else if(kind==4) {
        // Niobium-zirconium is a restrained grey metal tile with fine bevels.
        float pitch=1.0/8.0;
        vec2 q=fract(p/pitch)*pitch;
        vec2 edge=min(q,vec2(pitch)-q);
        float seam=max(pn_stroke(edge.x,0.0010,aa),pn_stroke(edge.y,0.0010,aa));
        float light=max(pn_stroke(q.x-0.0017,0.00065,aa),pn_stroke(q.y-0.0017,0.00065,aa));
        float dark=max(pn_stroke(q.x-(pitch-0.0018),0.0007,aa),pn_stroke(q.y-(pitch-0.0018),0.0007,aa));
        color=vec3(0.44,0.445,0.44)+vec3(micro*0.56-seam*0.19+light*0.22-dark*0.08);
        slope=grain.yz*0.00026;
        roughness=0.46;
    } else if(kind==5) {
        // The reference has broad horizontal black composite strips. Copper
        // return loops are geometry outside the face, never a copper overpaint.
        float pitch=1.0/30.0;
        float strip_y=p.y;
        float gap=pn_periodic(strip_y,pitch,0.0011,aa);
        alpha=1.0-gap;
        float lip=pn_periodic(strip_y+0.002,pitch,0.0005,aa);
        float strip=floor(strip_y/pitch);
        float broad=0.5;
        vec3 filaments=tk_sample(p*vec2(0.13,1.0),700.0,227,pixel);
        color=vec3(0.069,0.073,0.073)+vec3(broad*0.016+micro*0.25+(filaments.x-0.5)*0.004-gap*0.044+lip*0.025);
        slope=vec2(0.0,grain.z*0.000045);
        roughness=0.43;
    } else if(kind==6) {
        // Analytic reconstruction in the original 2048px reference coordinates.
        // Three four-column circuits have a wide central copper gutter; each
        // eight-row block has a larger gap than the ordinary cell spacing.
        vec2 rp=p*2048.0;
        float block=2048.0/3.0;
        vec2 group=floor(rp/block),within=mod(rp,vec2(block));
        float column=within.x<166.0?0.0:within.x<342.5?1.0:within.x<519.25?2.0:3.0;
        float center_x=column<0.5?84.5:column<1.5?247.0:column<2.5?438.0:600.5;
        float row=floor((within.y-12.5625)/81.875);
        float valid_row=step(0.0,row)*(1.0-step(8.0,row));
        float center_y=53.5+81.875*row;
        vec2 c=vec2(within.x-center_x,within.y-center_y);
        float aa_px=max(aa*2048.0,0.20);
        float rectangle=max(abs(c.x)-77.0,abs(c.y)-39.0);
        // Even columns lose only their two TOP corners. Odd columns lose only
        // their two BOTTOM corners. No row flips this orientation.
        float odd=mod(group.x*4.0+column,2.0);
        float diagonal=(abs(c.x)+mix(-c.y,c.y,odd)-(77.0+39.0-22.0))*0.70710678;
        float distance=max(rectangle,diagonal);
        float carrier_distance=mix(rectangle,max(rectangle,distance-3.0),step(0.0,c.x));
        float backing=(1.0-smoothstep(-aa_px,aa_px,carrier_distance))*valid_row;
        float cell_mask=(1.0-smoothstep(-1.8-aa_px,-1.8+aa_px,distance))*valid_row;
        vec3 substrate=vec3(176.0,91.0,68.0)/255.0;
        vec3 carrier=mix(vec3(141.0),vec3(182.0,158.0,150.0),step(0.0,c.x))/255.0;
        color=substrate;
        float cell_noise=tk_hash(ivec2(group*vec2(4.0,8.0)+vec2(column,max(row,0.0))),233);
        vec3 silicon=vec3(0.0007+cell_noise*0.0011+micro*0.018);
        float border=pn_stroke(distance,0.45,aa_px)*valid_row;
        // Independent solder ribbons: 47px and 17px wide, on the upper edge of
        // top-cut cells and the lower edge of bottom-cut cells. No silver grid.
        float ribbon_x=max(pn_stroke(c.x+46.5,23.5,aa_px),pn_stroke(c.x-37.5,8.5,aa_px));
        float ribbon_offset=mix(-44.0,45.0,odd);
        float ribbon_row=floor((within.y-53.5-ribbon_offset)/81.875+0.5);
        float ribbon_center=53.5+81.875*ribbon_row+ribbon_offset;
        float ribbon_y=pn_stroke(within.y-ribbon_center,mix(4.8,6.0,odd),aa_px);
        float ribbon_valid=step(0.0,ribbon_row)*(1.0-step(8.0,ribbon_row));
        float ribbon=ribbon_x*ribbon_y*ribbon_valid;
        float striation=pn_periodic(c.x,3.0,0.55,aa_px)*tk_resolved(1.0/3.0,aa_px);
        vec3 solder=vec3(169.0,173.0,170.0)/255.0+vec3(striation*0.065);
        color=mix(color,solder,ribbon);
        // A neighbouring crystal can cover the far end of a solder ribbon.
        // These layers are ordered physically, rather than drawing tabs over
        // the black silicon or truncating them at a nearest-cell partition.
        color=mix(color,carrier,backing);
        color=mix(color,silicon,cell_mask);
        color=mix(color,vec3(169.0,154.0,149.0)/255.0,border*0.73);
        // The six flat gold blanks are two SPECIFIC columns, not every fourth
        // cell. Their measured coordinates are independent of the crystal SDF.
        vec2 tile=mod(rp,vec2(2048.0));
        float gx0=1.0-smoothstep(-aa_px,aa_px,abs(tile.x-601.5)-81.5);
        float gx1=1.0-smoothstep(-aa_px,aa_px,abs(tile.x-1446.5)-83.5);
        float gy0=1.0-smoothstep(-aa_px,aa_px,abs(tile.y-47.5)-47.5);
        float gy1=1.0-smoothstep(-aa_px,aa_px,abs(tile.y-729.0)-48.0);
        float gy2=1.0-smoothstep(-aa_px,aa_px,abs(tile.y-1412.0)-48.0);
        float gold=max(gx0,gx1)*max(gy0,max(gy1,gy2));
        color=mix(color,vec3(188.0,165.0,129.0)/255.0,gold);
        roughness=0.64;slope=vec2(0.0);
    } else if(kind==8) {
        // Copper return tube on an open semicircular patch, with no opaque
        // rectangle behind it. The radial micro-profile is resolution independent.
        vec2 at=(uv-vec2(0.5))*2.0;
        float radial=length(at),center=0.73;
        float half_tube=0.25;
        float distance=abs(radial-center);
        float edge_aa=max(pixel/max(min(reference_size.x,reference_size.y)*.5,0.00001),0.0001);
        alpha=1.0-smoothstep(half_tube-edge_aa,half_tube+edge_aa,distance);
        float cross_tube=clamp((radial-center)/max(half_tube,0.0001),-1.0,1.0);
        float dome=sqrt(max(0.0,1.0-cross_tube*cross_tube));
        float key=pow(max(0.0,dome*.83-cross_tube*.45),5.0);
        float angle_fill=.78+.22*max(0.0,normalize(at+vec2(.00001)).y);
        color=(vec3(.115,.066,.025)+vec3(.31,.205,.095)*dome+vec3(.39,.31,.17)*key)*angle_fill;
        color+=vec3(micro*.45);roughness=.28;
    } else if(kind==9) {
        // Four horizontal cylindrical end seats from the reference frame.
        // The outward lip is grey 106; the recessed inward edge approaches 23.
        // Bottom seats mirror their UV in the mesh, preserving this profile.
        float across=clamp(uv.y,0.0,1.0);
        float intensity=pn_seat_profile(clamp(across*23.0-0.5,0.0,22.0))/255.0;
        color=vec3(intensity+micro*0.12);roughness=0.58;
    } else {
        // The supplied side beams are plain RGB~109 metal, not a four-sided
        // bevel frame. Their open geometry contains no top/bottom crossbars.
        vec3 brush=tk_sample(p*vec2(1.0,0.08),900.0,239,pixel);
        color=vec3(110.0/255.0)+vec3((brush.x-0.5)*0.0015+micro*0.10);
        roughness=0.60;
    }
    roughness=clamp(roughness*mf_roughness_scale,0.12,0.95);
    vec3 normal=normalize(vec3(-slope.x,slope.y,1.0));
    vec3 light=normalize(vec3(-0.34,0.41,1.0));
    float diffuse=max(0.0,dot(normal,light));
    float spec=pow(max(dot(normal,normalize(light+vec3(0.0,0.0,1.0))),0.0),mix(110.0,8.0,roughness));
    float gloss=(kind==2?0.032:(kind==6||kind==7||kind==9)?0.0:kind==4?0.008:0.006);
    float neutral=(kind==6||kind==9)?1.0:(0.91+0.09*diffuse);
    return vec4(clamp(color*neutral+vec3(spec*gloss),vec3(0.0),vec3(1.0)),alpha);
}
// Pressure-vessel materials share the ordinary canvas with tanks and panels.
// Reactor layout coordinates are measured from the original reference renders;
// the caller maps only the cropped occupied rectangle, never the empty canvas.
vec4 nr_over(vec4 under,vec4 over) {
    float a=over.a+under.a*(1.0-over.a);
    return vec4((over.rgb*over.a+under.rgb*under.a*(1.0-over.a))/max(a,0.000001),a);
}
float nr_box(vec2 p,vec2 center,vec2 half_size,float radius,float pixel) {
    return tk_box(p-center,half_size,radius,max(pixel*0.65,0.20));
}
)TANK2");
    code.append(R"TANK3(vec4 nr_body(vec2 p,float cx,float radius,float top,float bottom,float top_cap,float bottom_cap,int material_id,float pixel,float metres_per_reference,vec3 crew_finish) {
    float axial=p.y<top?(p.y-top)/top_cap:p.y>bottom?(p.y-bottom)/bottom_cap:0.0;
    float nx=(p.x-cx)/radius;
    vec2 q=vec2(nx,axial);
    float len=length(q);
    float metric=length(vec2(q.x/radius,q.y/(p.y<top?top_cap:bottom_cap)))/max(len,0.00001);
    float distance=(len-1.0)/max(metric,0.00001);
    float alpha=1.0-smoothstep(-pixel*0.65,pixel*0.65,distance);
    // Surface sampling is shared with tanks and armor at one fragment call
    // site; the crew overlays retain their original ordered alpha composition.
    if(material_id>=0)return vec4(crew_finish,alpha);
    vec2 at=vec2(asin(clamp(nx,-0.999,0.999)),p.y/radius);
    float footprint=pixel/radius;
    vec3 grain=tk_sample(at,142.0,307,footprint);
    vec3 fine=tk_sample(tk_rot(at,0.41),439.0,311,footprint);
    vec2 slope=grain.yz*0.00135+tk_rot(fine.yz,-0.41)*0.00024;
    float facing=sqrt(max(0.0,1.0-min(1.0,dot(q,q))));
    float key=exp(-pow((nx+slope.x*0.18)/0.235,2.0));
    float broad=exp(-pow(nx/0.46,2.0));
    float end_light=pow(facing,1.3);
    float brightness=0.009+0.91*key*end_light+0.025*broad*facing;
    float relief=(grain.x-0.5)*0.025+(fine.x-0.5)*0.010;
    brightness+=relief*(0.35+key*0.90);
    return vec4(clamp(vec3(brightness),vec3(0.0),vec3(1.0)),alpha);
}
vec4 nr_band(vec2 p,vec2 center,vec2 half_size,float pixel) {
    float nx=(p.x-center.x)/max(half_size.x,0.001);
    float y=abs(p.y-center.y)/max(half_size.y,0.001);
    float soft=exp(-pow(nx/0.405,2.0));
    float edge=smoothstep(0.78,1.0,y);
    vec3 grain=tk_sample(p/1000.0,650.0,317,pixel/1000.0);
    float value=(0.104+0.866*soft)*(1.0-edge*0.20)+(grain.x-0.5)*0.003;
    return vec4(vec3(value),nr_box(p,center,half_size,min(6.0,half_size.y*.30),pixel));
}
vec4 nr_neck(vec2 p,vec2 center,vec2 half_size,float pixel) {
    float nx=(p.x-center.x)/max(half_size.x,0.001);
    float end=abs(p.y-center.y)/max(half_size.y,0.001);
    float value=(0.045+0.51*exp(-pow(nx/.38,2.0)))*(1.0-smoothstep(.66,1.0,end)*.32);
    return vec4(vec3(value),nr_box(p,center,half_size,7.0,pixel));
}
vec3 nr_badge(vec2 uv,float pixel) {
    float aa=max(pixel,0.0001);
    float key=exp(-pow((uv.x-.5)/.32,2.0));
    vec3 yellow=mix(vec3(.46,.45,.001),vec3(1.0,.995,.86),key);
    float side=max((.5-uv.x-.55*(uv.y-.10))/1.14127,(uv.x-.5-.55*(uv.y-.10))/1.14127);
    float tri=max(uv.y-.90,side);
    float outline=(1.0-smoothstep(-aa,aa,tri))*smoothstep(-.048-aa,-.048+aa,tri);
    vec2 d=uv-vec2(.5,.64);
    float r=length(d),angle=atan(d.y,d.x);
    float sector=smoothstep(.47-aa*3.0,.53+aa*3.0,cos(3.0*(angle-TK_PI*.5)));
    float lobes=(1.0-smoothstep(.157-aa,.157+aa,r))*smoothstep(.048-aa,.048+aa,r)*sector;
    float center=1.0-smoothstep(.023-aa,.023+aa,r);
    float mark=max(outline,max(lobes,center));
    // Tiny paint wear perturbs only the ink, preserving the warning silhouette.
    vec3 wear=tk_sample(uv,113.0,331,aa);
    mark*=1.0-smoothstep(.80,.94,wear.x)*.33;
    return mix(yellow,vec3(.003),mark);
}
vec4 nr_label(vec2 p,vec4 bounds,float pixel) {
    vec2 center=(bounds.xy+bounds.zw)*.5,half_size=(bounds.zw-bounds.xy)*.5;
    vec2 uv=(p-bounds.xy)/(bounds.zw-bounds.xy);
    return vec4(nr_badge(uv,pixel/min(half_size.x,half_size.y)*.5),nr_box(p,center,half_size,0.0,pixel));
}
)TANK3");
    code.append(R"TANK3M(// Thermal overlays need the identical analytic coverage, never a second
// evaluation of metal, nine crew finishes, labels or construction hardware.
// Keeping this small alpha program separate also avoids duplicating the large
// surface call graph in every native ANGLE canvas/mesh shader variant.
float nr_body_alpha(vec2 p,float cx,float radius,float top,float bottom,float top_cap,float bottom_cap,float pixel) {
    float axial=p.y<top?(p.y-top)/top_cap:p.y>bottom?(p.y-bottom)/bottom_cap:0.0;
    vec2 q=vec2((p.x-cx)/radius,axial);float len=length(q);
    float metric=length(vec2(q.x/radius,q.y/(p.y<top?top_cap:bottom_cap)))/max(len,.00001);
    return 1.0-smoothstep(-pixel*.65,pixel*.65,(len-1.0)/max(metric,.00001));
}
float nr_alpha_over(float under,float over) {return over+under*(1.0-over);}
float nr_band_alpha(vec2 p,vec2 center,vec2 half_size,float pixel) {
    return nr_box(p,center,half_size,min(6.0,half_size.y*.30),pixel);
}
float nr_surface_alpha(int variant,vec2 uv,vec2 physical_size,vec2 uv_dx,vec2 uv_dy) {
    if(variant>=3) {
        float length_px=max(.10,physical_size.x/physical_size.y)*1014.0;
        float neck=min(36.0,length_px*.08),cap=min(253.0,max(1.0,(length_px-neck*2.0)*.40));
        vec2 p=vec2(1024.0+(uv.y-.5)*1014.0,(uv.x-.5)*length_px);
        float pixel=max(length(vec2(uv_dx.y*1014.0,uv_dx.x*length_px)),length(vec2(uv_dy.y*1014.0,uv_dy.x*length_px)));
        float top=-length_px*.5,bottom=length_px*.5;
        float result=nr_body_alpha(p,1024.0,495.0,top+31.0+cap,bottom-31.0-cap,cap,cap,pixel);
        result=nr_alpha_over(result,nr_box(p,vec2(1024.0,top+neck*.5),vec2(98.0,neck*.5),7.0,pixel));
        result=nr_alpha_over(result,nr_box(p,vec2(1024.0,bottom-neck*.5),vec2(98.0,neck*.5),7.0,pixel));
        float first=min(310.0,length_px*.22);
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1024.0,top+first),vec2(506.0,min(22.0,length_px*.024)),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1024.0,-length_px*.165),vec2(506.0,min(22.0,length_px*.024)),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1024.0,length_px*.165),vec2(506.0,min(22.0,length_px*.024)),pixel));
        return nr_alpha_over(result,nr_band_alpha(p,vec2(1024.0,bottom-first),vec2(506.0,min(20.0,length_px*.024)),pixel));
    }
    vec2 crop_origin=variant==0?vec2(840.0,1288.0):variant==1?vec2(517.0,491.0):vec2(517.0,99.0);
    vec2 crop_size=variant==0?vec2(368.0,618.0):variant==1?vec2(1014.0,1415.0):vec2(1014.0,1807.0);
    vec2 p=crop_origin+uv*crop_size;float pixel=max(length(uv_dx*crop_size),length(uv_dy*crop_size));
    float result;
    if(variant==0) {
        result=nr_body_alpha(p,1023.5,167.0,1385.0,1808.0,85.0,80.0,pixel);
        result=nr_alpha_over(result,nr_box(p,vec2(1023.5,1303.0),vec2(96.0,15.0),7.0,pixel));
        result=nr_alpha_over(result,nr_box(p,vec2(1023.5,1889.0),vec2(96.0,16.0),7.0,pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,1425.0),vec2(184.0,26.0),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,1767.5),vec2(184.0,26.0),pixel));
        return nr_alpha_over(result,nr_box(p,vec2(1024.0,1589.0),vec2(93.0),0.0,pixel));
    }
    result=nr_body_alpha(p,1023.5,495.0,variant==1?1220.0:382.0,1623.0,variant==1?300.0:253.0,253.0,pixel);
    result=nr_alpha_over(result,nr_box(p,vec2(1024.0,1888.0),vec2(98.0,17.0),7.0,pixel));
    if(variant==1) {
        result=nr_alpha_over(result,nr_body_alpha(p,815.0,152.0,584.0,913.0,81.0,80.0,pixel));
        result=nr_alpha_over(result,nr_body_alpha(p,1238.0,151.0,584.0,913.0,81.0,80.0,pixel));
        result=nr_alpha_over(result,nr_body_alpha(p,1025.5,147.5,584.0,913.0,81.0,80.0,pixel));
        result=nr_alpha_over(result,nr_box(p,vec2(1023.5,506.0),vec2(96.0,15.0),7.0,pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,611.5),vec2(383.0,15.0),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,883.0),vec2(382.0,16.5),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,1241.0),vec2(506.0,22.0),pixel));
        result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,1601.0),vec2(507.0,20.0),pixel));
        return nr_alpha_over(result,nr_box(p,vec2(1024.0,1415.0),vec2(138.0,126.0),0.0,pixel));
    }
    result=nr_alpha_over(result,nr_box(p,vec2(1023.5,117.0),vec2(96.0,18.0),7.0,pixel));
    result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,407.0),vec2(506.0,22.0),pixel));
    result=nr_alpha_over(result,nr_band_alpha(p,vec2(1023.5,1599.5),vec2(507.0,20.0),pixel));
    return nr_alpha_over(result,nr_box(p,vec2(1024.0,1024.0),vec2(235.0,233.0),0.0,pixel));
}
)TANK3M");
    code.append(R"TANK3D(vec3 vd_pipe(vec3 color,float distance,float radius,float pixel) {
    float aa=max(pixel*.65,radius*.025);
    float mask=vd_stroke(distance,radius,aa);
    float facing=clamp(1.0-distance/max(radius,.0001),0.0,1.0);
    vec3 steel=vec3(.13,.155,.17)+vec3(.49,.50,.50)*facing;
    return mix(color,steel,mask*.96);
}
vec3 vd_reactor_fittings(vec3 color,vec2 p,int variant,float pixel) {
    if(pixel>=15.0)return color;
    float radius=variant==0?167.0:495.0,cx=1023.5;
    float top=variant==0?1456.0:variant==1?1285.0:495.0;
    float bottom=variant==0?1726.0:variant==1?1553.0:1514.0;
    float pipe_radius=variant==0?3.6:7.5;
    vec3 before=color;
    // Mirror the two independent pipe assemblies into one local coordinate.
    // A union of the vertical segment and nearest return elbow preserves all
    // six connected segments without six inlined shading calls.
    float sign_side=p.x<cx?-1.0:1.0;
    vec2 pipe_at=vec2(abs(p.x-cx)-radius*.78,p.y);
    float axial_distance=pipe_at.y-clamp(pipe_at.y,top,bottom);
    float vertical_distance=length(vec2(pipe_at.x,axial_distance));
    float end_distance=min(abs(pipe_at.y-top),abs(pipe_at.y-bottom));
    float elbow_distance=length(vec2(pipe_at.x-clamp(pipe_at.x,-radius*.15,0.0),end_distance));
    color=vd_pipe(color,min(vertical_distance,elbow_distance),pipe_radius,pixel);
    if(pixel<5.0) {
        // Three separated clamp rows per side: floor chooses the closest row
        // in their finite array, then the original clamp and fastener shade.
        float row=clamp(floor((p.y-top)*3.0/(bottom-top)),0.0,2.0);
        vec2 center=vec2(cx+sign_side*radius*.78,mix(top,bottom,(row+.5)/3.0));
        float clamp_mask=vd_box(p-center,vec2(pipe_radius*2.0,pipe_radius*.80),pipe_radius*.18,max(pixel*.65,.02));
        color=mix(color,vec3(.34,.38,.40),clamp_mask*.96);
        color=vd_fastener(color,p,center+vec2(sign_side*pipe_radius*1.28,0.0),pipe_radius*.48,pixel);
    }
    vec2 center=variant==0?vec2(cx,1718.0):variant==1?vec2(cx,1180.0):vec2(cx,1430.0);
    vec2 half_size=variant==0?vec2(43.0,20.0):vec2(114.0,53.0);
    color=vd_hatch(color,p,center,half_size,pixel);
    return mix(before,color,1.0-smoothstep(6.0,15.0,pixel));
}
vec4 nr_surface(int variant,vec2 uv,vec2 physical_size,vec2 uv_dx,vec2 uv_dy,vec3 crew_finish) {
    if(variant>=3) {
        // Crew pods keep their existing local X axis. Resize extends the centre;
        // dome depth, neck diameter and bands follow the cross-section diameter.
        float length_px=max(.10,physical_size.x/physical_size.y)*1014.0;
        float neck=min(36.0,length_px*.08),cap=min(253.0,max(1.0,(length_px-neck*2.0)*.40));
        vec2 p=vec2(1024.0+(uv.y-.5)*1014.0,(uv.x-.5)*length_px);
        float pixel=max(length(vec2(uv_dx.y*1014.0,uv_dx.x*length_px)),length(vec2(uv_dy.y*1014.0,uv_dy.x*length_px)));
        float top=-length_px*.5,bottom=length_px*.5;
        vec4 result=nr_body(p,1024.0,495.0,top+31.0+cap,bottom-31.0-cap,cap,cap,variant-3,pixel,physical_size.y/1014.0,crew_finish);
        result=nr_over(result,nr_neck(p,vec2(1024.0,top+neck*.5),vec2(98.0,neck*.5),pixel));
        result=nr_over(result,nr_neck(p,vec2(1024.0,bottom-neck*.5),vec2(98.0,neck*.5),pixel));
        float first=min(310.0,length_px*.22);
        result=nr_over(result,nr_band(p,vec2(1024.0,top+first),vec2(506.0,min(22.0,length_px*.024)),pixel));
        result=nr_over(result,nr_band(p,vec2(1024.0,-length_px*.165),vec2(506.0,min(22.0,length_px*.024)),pixel));
        result=nr_over(result,nr_band(p,vec2(1024.0,length_px*.165),vec2(506.0,min(22.0,length_px*.024)),pixel));
        result=nr_over(result,nr_band(p,vec2(1024.0,bottom-first),vec2(506.0,min(20.0,length_px*.024)),pixel));
        vec2 physical_local=vec2(p.y,1024.0-p.x)*(physical_size.y/1014.0);
        result.rgb=vd_vessel_fittings(result.rgb,physical_local,physical_size.x,physical_size.y,cap*physical_size.y/1014.0,pixel*physical_size.y/1014.0,true,variant-3);
        return result;
    }
    vec2 crop_origin=variant==0?vec2(840.0,1288.0):variant==1?vec2(517.0,491.0):vec2(517.0,99.0);
    vec2 crop_size=variant==0?vec2(368.0,618.0):variant==1?vec2(1014.0,1415.0):vec2(1014.0,1807.0);
    vec2 p=crop_origin+uv*crop_size;
    float pixel=max(length(uv_dx*crop_size),length(uv_dy*crop_size));
    vec4 result=vec4(0.0);
    if(variant==0) {
        result=nr_body(p,1023.5,167.0,1385.0,1808.0,85.0,80.0,-1,pixel,0.001,crew_finish);
        result=nr_over(result,nr_neck(p,vec2(1023.5,1303.0),vec2(96.0,15.0),pixel));
        result=nr_over(result,nr_neck(p,vec2(1023.5,1889.0),vec2(96.0,16.0),pixel));
        result=nr_over(result,nr_band(p,vec2(1023.5,1425.0),vec2(184.0,26.0),pixel));
        result=nr_over(result,nr_band(p,vec2(1023.5,1767.5),vec2(184.0,26.0),pixel));
        result=nr_over(result,nr_label(p,vec4(931.0,1496.0,1117.0,1682.0),pixel));
    } else {
        result=nr_body(p,1023.5,495.0,variant==1?1220.0:382.0,1623.0,variant==1?300.0:253.0,253.0,-1,pixel,0.001,crew_finish);
        result=nr_over(result,nr_neck(p,vec2(1024.0,1888.0),vec2(98.0,17.0),pixel));
        if(variant==1) {
            result=nr_over(result,nr_body(p,815.0,152.0,584.0,913.0,81.0,80.0,-1,pixel,0.001,crew_finish));
            result=nr_over(result,nr_body(p,1238.0,151.0,584.0,913.0,81.0,80.0,-1,pixel,0.001,crew_finish));
            result=nr_over(result,nr_body(p,1025.5,147.5,584.0,913.0,81.0,80.0,-1,pixel,0.001,crew_finish));
            result=nr_over(result,nr_neck(p,vec2(1023.5,506.0),vec2(96.0,15.0),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,611.5),vec2(383.0,15.0),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,883.0),vec2(382.0,16.5),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,1241.0),vec2(506.0,22.0),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,1601.0),vec2(507.0,20.0),pixel));
            result=nr_over(result,nr_label(p,vec4(886.0,1289.0,1162.0,1541.0),pixel));
        } else {
            result=nr_over(result,nr_neck(p,vec2(1023.5,117.0),vec2(96.0,18.0),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,407.0),vec2(506.0,22.0),pixel));
            result=nr_over(result,nr_band(p,vec2(1023.5,1599.5),vec2(507.0,20.0),pixel));
            result=nr_over(result,nr_label(p,vec4(789.0,791.0,1259.0,1257.0),pixel));
        }
    }
    result.rgb=vd_reactor_fittings(result.rgb,p,variant,pixel);
    return result;
}

// NTR metal has its own studio response: broad reflected light, readable dark
// sides, and a soft shoulder below white. Tank/frame/panel lighting is unchanged.
vec3 ntr_display(vec3 radiance) {
    return pow(vec3(1.0)-exp(-max(radiance,vec3(0.0))*1.12),vec3(.454545));
}
vec3 ntr_reflection(vec3 normal,float roughness) {
    vec2 angle=2.0*vec2(atan(normal.x,max(.001,normal.z)),atan(normal.y,max(.001,normal.z)));
    vec2 width=vec2(2.35+roughness*.7,.35+roughness*.55);
    vec2 q=(angle-vec2(-.10,.06))/width;
    float key=exp(-.5*dot(q,q));
    // Distinct, softly blurred studio strips give machined metal alternating
    // reflected surroundings, rather than the diffuse ramp of a plastic tube.
    vec2 side=(angle-vec2(-.32,-1.65))/vec2(2.8,.15+roughness*.35);
    vec2 opposite=(angle-vec2(.20,1.80))/vec2(3.1,.23+roughness*.42);
    float cool=exp(-.5*dot(side,side));
    float warm=exp(-.5*dot(opposite,opposite));
    float fill=exp(-angle.y*angle.y*.13-angle.x*angle.x*.035);
    float rim=pow(max(0.0,1.0-normal.z),5.0);
    return vec3(.065,.070,.078)+vec3(.075)*fill+vec3(1.70,1.67,1.62)*key
        +vec3(.30,.35,.42)*cool+vec3(.22,.195,.16)*warm+vec3(.045)*rim;
}
// Fabric wires are millimetres, not metre-scale checker tiles. Once unresolved,
// their contrast fades to the mean so zooming out cannot create moire or white Xs.
float ntr_weave(vec2 p,vec2 pitch,float pixel) {
    vec2 phase=2.0*TK_PI*p/pitch;
    vec2 visible=vec2(tk_resolved(1.0/pitch.x,pixel),tk_resolved(1.0/pitch.y,pixel));
    vec2 wave=cos(phase)*visible;
    return .5+.20*(wave.x+wave.y)+.08*wave.x*wave.y;
}
vec3 ntr_detail(vec2 p,float frequency,int seed,float pixel) {
    // Fine pits and machining must disappear into the filtered mean, and do
    // not need their hash/gradient work when too small to reach one pixel.
    if(frequency*pixel>=1.25)return vec3(.5,0.0,0.0);
    return tk_sample(p,frequency,seed,pixel);
}
// UV.x's small fractional tag stores the interpolated analytic dr/dx angle.
// This continuous normal follows the Hermite bell profile rather than taking
// a different derivative on every triangle. CUSTOM0 remains across/radius.
)TANK3D");
    code.append(battery_material_shader_source());
    code.append(ciws_material_shader_source());
    code.append(laser_material_shader_source());
    code.append(kkv_material_shader_source());
    code.append(infrared_material_shader_source());
    code.append(fusion_material_shader_source());
    code.append(R"TANK4(vec3 ntr_finish(int material,float axial,vec2 cylinder,float slope_angle,float material_scale) {
    if(material>=14&&material<=22)return mf_battery_finish(material-14,axial,cylinder,slope_angle);
    if(material>=23&&material<=30){vec2 physical_optical=cylinder;physical_optical.x*=max(.001,material_scale);return mf_ciws_finish(material-23,axial,physical_optical,slope_angle);}
    bool planar=cylinder.y<0.0;
    float radius=max(abs(cylinder.y),.000001);
    float across=clamp(cylinder.x/radius,-.99999,.99999);
    vec2 p=vec2(axial,planar?cylinder.x:asin(across)*radius);
    float pixel=max(length(dFdx(p)),length(dFdy(p)));
    vec3 mottling=ntr_detail(p,37.0,623,pixel);
    if(material==5)return vec3(.012,.016,.020)*(.96+.08*mottling.x);
    if(material==6)return vec3(.075,.083,.090)*(.95+.10*mottling.x);
    if(material==4){
        float weave=ntr_weave(p,vec2(.018,.012),pixel);
        // The reference wing is a dark opaque woven sheet. Its displayed
        // midtone must stay distinct from the black construction grid.
        return vec3(.185,.203,.218)*(.95+.10*mottling.x)+vec3(.075,.080,.085)*(weave-.5);
    }
    float slope=planar?0.0:tan(clamp(slope_angle,-1.56,1.56));
    vec3 normal=planar?vec3(0.0,0.0,1.0):normalize(vec3(-slope,across,sqrt(max(.00001,1.0-across*across))));
    vec2 machined=p*vec2(1.0,.11);
    float grain_pixel=max(length(dFdx(machined)),length(dFdy(machined)));
    vec3 machining=ntr_detail(machined,110.0,619,grain_pixel);
    vec3 grain=ntr_detail(machined,520.0,631,grain_pixel);
    vec3 pits=ntr_detail(p,190.0,641,pixel);
    // Longer worn machining traces remain legible at construction scale;
    // submillimetre brushing and point pitting appear only when zoom resolves it.
    normal=normalize(normal+vec3(machining.y*.000035+grain.y*.000012+pits.y*.000035,
        machining.z*.000050+grain.z*.000020+pits.z*.000035,0.0));
    vec3 reflectance=vec3(.56,.575,.59);float roughness=.42;
    float cooling_wave=0.0;
    if(material==13){
        // Longitudinal regenerative-cooling channels follow cone angle. Their
        // pitch expands with the bell; derivatives suppress subpixel shimmer.
        float phase=asin(across)*96.0;
        float resolved=1.0-smoothstep(.45,2.2,fwidth(phase));
        cooling_wave=cos(phase)*resolved;
        vec3 tangent=vec3(0.0,sqrt(max(.00001,1.0-across*across)),-across);
        normal=normalize(normal+tangent*(sin(phase)*.055*resolved));
        reflectance=vec3(.28,.305,.335);roughness=.40;
    }
    if(material==1){reflectance=vec3(.085,.112,.151);roughness=.48;}
    if(material==2){reflectance=vec3(.68,.235,.078);roughness=.43;}
    if(material==3){reflectance=vec3(.61,.405,.155);roughness=.36;}
    if(material==7){reflectance=vec3(.245,.265,.285);roughness=.57;}
    if(material==8){reflectance=vec3(.102,.108,.116);roughness=.60;}
    if(material==9){reflectance=vec3(.62,.63,.645);roughness=.25;}
    // Lacquered valves and accumulator bottles in the chemical-engine refs.
    // Keep the same analytic cylinder normal; pigment has a softer metal tint.
    if(material==10){reflectance=vec3(.52,.018,.012);roughness=.26;}
    if(material==11){reflectance=vec3(.012,.21,.46);roughness=.23;}
    if(material==12){reflectance=vec3(.045,.15,.035);roughness=.32;}
    float finish_variation=material==9?.035:.06;
    roughness=clamp(roughness*mf_roughness_scale+finish_variation*(mottling.x-.5)+.05*(machining.x-.5),.18,.80);
    float pitting=smoothstep(.68,.90,pits.x);
    float variation=.975+.05*mottling.x+.05*(machining.x-.5)+.025*(grain.x-.5)-.045*pitting;
    if(material==13)variation=.90+.16*cooling_wave+.02*(machining.x-.5);
    if(material==2){
        vec3 oxide=ntr_detail(p*vec2(.65,1.25),13.0,653,pixel*1.25);
        variation=(.95+.10*mottling.x+.05*(machining.x-.5))*(.97+.06*oxide.x);
        reflectance*=mix(vec3(1.0),vec3(.78,.67,.57),smoothstep(.50,.82,oxide.x)*.14);
    }
    if(material==1||material==8)variation=.98+.04*mottling.x;
    if(material==9)variation=.985+.03*mottling.x+.015*(grain.x-.5);
    vec3 radiance=reflectance*ntr_reflection(normal,roughness)*variation+vec3(.0035);
    if(material>=10&&material<=12)radiance+=ntr_reflection(normal,.16)*.028;
    if(material==7){
        float mesh=ntr_weave(p,vec2(.006,.0045),pixel);
        radiance*=.88+.24*mesh;
    }
    if(material==8){
        float graphite=ntr_weave(p,vec2(.0025,.004),pixel);
        radiance*=.95+.10*graphite;
    }
    return ntr_display(radiance);
}
)TANK4");
    code.append(R"ENGINE_HEAT(
vec4 mf_engine_emission(float kelvin){
    if(kelvin<600.0)return vec4(0.0);
    float at=clamp((kelvin-500.0)*(127.0/5500.0),0.0,127.0);
    int low=int(floor(at));return mix(mf_engine_blackbody[low],mf_engine_blackbody[min(low+1,127)],fract(at));
}
vec3 mf_engine_heat(vec3 metal,float nozzle_kelvin,float body_kelvin,vec2 thermal){
    if(nozzle_kelvin<600.0&&body_kelvin<600.0)return metal;
    float kelvin=body_kelvin;
    if(thermal.y>0.0){
        float weight=(0.6+0.8*exp(-3.0*clamp(thermal.x,0.0,1.0)))/thermal.y;
        // Area-normalized wall radiance profile around the lumped nozzle
        // state. This is a visual subdivision, not exhaust-gas temperature.
        kelvin=pow(max(0.0,pow(max(3.0,nozzle_kelvin),4.0)-81.0)*weight+81.0,0.25);
    }
    vec4 light=mf_engine_emission(kelvin);
    // Add wall radiance to the reflected metal through a soft exposure curve.
    // Cold reflection remains exact; highlights and ribs retain their contrast
    // rather than being replaced by a flat, clipped orange material.
    vec3 reflected=pow(max(metal,vec3(0.0)),vec3(2.2));
    float exposure=light.a*pow(max(0.0,(kelvin-600.0)/1600.0),1.4);
    vec3 emitted=pow(max(light.rgb,vec3(0.0)),vec3(2.2))*exposure;
    vec3 exposed=vec3(1.0)-(vec3(1.0)-reflected)*exp(-emitted);
    return pow(max(exposed,vec3(0.0)),vec3(1.0/2.2));
}
)ENGINE_HEAT");
    code.append(R"PAINT(void fragment() {
    vec4 vertex_color=COLOR;
    if(mf_paint.w>0.0){
        // Unroll the visible half-cylinder around the original brush center.
        // The extension past either rim is linear, never a repeated back face.
        bool shell=tank_dimensions.x<0.0;
        float radial=shell?frame_optical.x/max(frame_optical.y,.000001):frame_optical.x;
        float across=clamp(radial,-1.0,1.0);
        float arc=asin(across)+(radial-across);
        vec2 paint_uv=UV+mf_paint.xy*arc;
        vec4 pigment=texture(TEXTURE,paint_uv);
        vec2 mask=step(vec2(0.0),paint_uv)*step(paint_uv,vec2(1.0));
        float illumination=1.0;
        // The projected preview outside the host stays translucent and unlit.
        if(tank_dimensions.y>0.0){
            float axial=shell?0.0:clamp(abs(frame_optical.y)-tank_dimensions.x,0.0,1.0);
            float depth=sqrt(max(.00001,1.0-across*across-axial*axial));
            vec3 n=normalize(vec3(sign(frame_optical.y)*axial*tank_dimensions.y,across,depth));
            float diffuse=max(dot(n,normalize(vec3(-.10,0.0,1.0))),0.0);
            // Reuse the painted tank's softbox, cap falloff and tone curve.
            // A neutral response preserves the original pigment hue and alpha.
            float softbox=tk_environment(n,clamp(.44*mf_roughness_scale,.08,.95)).r;
            float exposure=1.35*(.07+.93*pow(diffuse,4.0))+.074*softbox;
            exposure*=mix(1.0,.68,smoothstep(.10,.98,axial));
            illumination=min(1.0,tk_tone(vec3(exposure)).r*1.04);
        }
        COLOR=vec4(pigment.rgb*(illumination*mf_paint.z),pigment.a*mf_paint.w*mask.x*mask.y);
    } else {
)PAINT");
    code.append(R"TANK4A(
#ifdef MF_AUTHORED_PLUME
    if(UV.x<=-9000.5) {
        COLOR=vec4(mf_authored_rgba.rgb,mf_authored_rgba.a*mf_authored_level);
    } else {
#endif
    // Derivatives are evaluated before any material-dependent branch.
    vec2 panel_dx=dFdx(UV),panel_dy=dFdy(UV);
    vec2 panel_metres_dx=dFdx(frame_optical),panel_metres_dy=dFdy(frame_optical);
    vec2 radius_gradient=vec2(dFdx(frame_optical.y),dFdy(frame_optical.y));
    vec2 metric_frame_radius_gradient=vec2(dFdx(tank_dimensions.x),dFdy(tank_dimensions.x));
    vec2 metric_frame_axial_gradient=vec2(dFdx(tank_dimensions.y),dFdy(tank_dimensions.y));
    float tag_kind=floor((UV.x-18.0)*0.5);
    float tag_u=UV.x-(18.0+tag_kind*2.0);
    bool body_tag=UV.x>=18.0&&UV.x<=35.0001&&tag_u>=0.0&&tag_u<=1.0001&&((UV.y>=0.0&&UV.y<=1.0001)||(UV.y>=4.0&&UV.y<=5.0001));
    float panel_kind=floor((UV.x-48.0+0.01)*0.5);
    float panel_u=UV.x-(48.0+panel_kind*2.0);
    bool panel_tag=tank_tagged&&UV.x>=47.999&&UV.x<=67.001&&panel_u>=-0.001&&panel_u<=1.001&&UV.y>=-0.001&&UV.y<=1.001;
    float armor_index=floor((UV.x-120.0+0.01)*0.5);
    float armor_u=UV.x-(120.0+armor_index*2.0);
    bool armor_tag=tank_tagged&&UV.x>=119.999&&UV.x<=317.001&&armor_u>=-.001&&armor_u<=1.001&&UV.y>=-.001&&UV.y<=11.001;
    float emissive_kind=floor((UV.x-400.0+0.01)*0.5);
    float emissive_u=UV.x-(400.0+emissive_kind*2.0);
    bool emissive_panel_tag=tank_tagged&&UV.x>=399.999&&UV.x<=419.001&&emissive_u>=-0.001&&emissive_u<=1.001&&UV.y>=-0.001&&UV.y<=1.001;
    float emissive_vessel_kind=floor((UV.x-80.0+0.01)*0.5);
    float emissive_vessel_u=UV.x-(80.0+emissive_vessel_kind*2.0);
    bool emissive_vessel_tag=tank_tagged&&UV.x>=79.999&&UV.x<=103.001&&emissive_vessel_u>=-0.001&&emissive_vessel_u<=1.001&&UV.y<0.0&&UV.y>=-1.001;
    float vessel_kind=floor((UV.x-80.0+0.01)*0.5);
    float vessel_u=UV.x-(80.0+vessel_kind*2.0);
    bool vessel_tag=tank_tagged&&UV.x>=79.999&&UV.x<=103.001&&vessel_u>=-0.001&&vessel_u<=1.001&&UV.y>=-0.001&&UV.y<=1.001;
    // High-offset material tags are selectors, not metric coordinates. At deep
    // zoom their float UV derivative can alternate between zero and one ULP,
    // changing the inferred vessel dimensions on adjacent pixels. Carry exact
    // local metres and dimensions for cold bodies, thermal masks and scars.
    bool metric_vessel=(vessel_tag||emissive_vessel_tag)&&tank_dimensions.x>0.0&&tank_dimensions.y>0.0;
    float vessel_width=exp2((round(vertex_color.g*255.0)*256.0+round(vertex_color.b*255.0))/3072.0-12.0);
    float vessel_du=max(length(vec2(panel_dx.x,panel_dy.x)),.000000001);
    float vessel_dv=max(length(vec2(panel_dx.y,panel_dy.y)),.000000001);
    vec2 vessel_size=metric_vessel?tank_dimensions:vec2(vessel_width,vessel_width*vessel_du/vessel_dv);
    vec2 vessel_coordinates=metric_vessel?vec2(.5)+frame_optical*vec2(1.0,-1.0)/vessel_size:vec2(vessel_u,abs(UV.y));
    vec2 vessel_dx=metric_vessel?panel_metres_dx*vec2(1.0,-1.0)/vessel_size:panel_dx;
    vec2 vessel_dy=metric_vessel?panel_metres_dy*vec2(1.0,-1.0)/vessel_size:panel_dy;
    // Prepare one common physical sample, then execute the full nine-finish
    // material program only once. D3D11 compilers otherwise inline this large
    // program independently in armor, crew and tank call graphs on cold start.
    vec3 common_normal=vec3(0.0,0.0,1.0),common_tx=vec3(1.0,0.0,0.0),common_ty=vec3(0.0,1.0,0.0);
    vec2 common_p=vec2(0.0),body_local=vec2(0.0);
    float common_pixel=1.0,common_cap=0.0,body_width=1.0,body_height=1.0,body_length=1.0,body_cap=0.0;
    bool body_capsule=false;
    int common_finish=-1,prepared_armor_mode=0,prepared_armor_index=0;
    vec3 armor_normal=common_normal,armor_tx=common_tx,armor_ty=common_ty;
    vec2 armor_p=common_p;float armor_pixel=1.0;
    if(armor_tag) {
        int mode=int(floor((UV.y+.01)*.5));float v=UV.y-float(mode)*2.0;
        vec2 uv=clamp(vec2(armor_u,v),vec2(0.0),vec2(1.0));
        float code=round(vertex_color.g*255.0)*256.0+round(vertex_color.b*255.0);
        float width=exp2(code/3072.0-12.0);
        float du=max(length(vec2(panel_dx.x,panel_dy.x)),.000000001),dv=max(length(vec2(panel_dx.y,panel_dy.y)),.000000001);
        vec2 size=vec2(width,width*du/dv),local=(uv-vec2(.5))*size;float across=0.0;
        if(mode==5){
            // Frame CUSTOM0 transports actual meridian/local-Y metres and
            // local radius/projected-X metres. A localized hood never changes the authored
            // angular reference radius encoded in the material-width channel.
            across=clamp(frame_optical.y/max(tank_dimensions.x,.000001),-.99999,.99999);
            float slope=dot(metric_frame_radius_gradient,metric_frame_axial_gradient)/max(dot(metric_frame_axial_gradient,metric_frame_axial_gradient),.000000000001);
            armor_normal=normalize(vec3(-slope,across,sqrt(max(.00001,1.0-across*across))));
            // The projected front meridian meets both asymmetric sides at X.
            // Blend toward their actual arc lengths around the circumference,
            // avoiding a new material seam where the upper/lower halves meet.
            armor_p=vec2(mix(tank_dimensions.y,frame_optical.x,across*across),asin(across)*width);
        }else{
            float radius_factor=mode==4?max(frame_optical.y,.000001):1.0;
            across=clamp((mode==4?frame_optical.x:(.5-v)*2.0)/radius_factor,-.99999,.99999);
            float depth=sqrt(max(.00001,1.0-across*across));
            vec2 axial_gradient=width*vec2(panel_dx.x,panel_dy.x);
            float axial_gradient_squared=max(dot(axial_gradient,axial_gradient),.000000000001);
            float cone_slope=mode==4?size.y*.5*dot(radius_gradient,axial_gradient)/axial_gradient_squared:0.0;
            armor_normal=normalize(vec3(-cone_slope,across,depth));
            armor_p=vec2(local.x,asin(across)*size.y*.5);
        }
        if(mode==2){armor_normal=vec3(0.0,0.0,1.0);armor_p=local;}
        if(mode==1||mode==3){armor_normal=normalize(vec3(mode==1?-.82:.82,across*.12,.55));armor_p=vec2(local.x,local.y);}
        armor_tx=normalize(vec3(armor_normal.z,0.0,-armor_normal.x));armor_ty=normalize(cross(armor_normal,armor_tx));
        armor_pixel=max(length(dFdx(armor_p)),length(dFdy(armor_p)));
        prepared_armor_index=clamp(int(armor_index),0,98);prepared_armor_mode=mode;
        vec4 detail=armor_detail[prepared_armor_index];int kind=int(round(detail.x));
        int reference_finish=int(round(detail.w))-1;
        common_finish=reference_finish>=0?reference_finish:(kind==8?5:-1);
        common_normal=armor_normal;common_tx=armor_tx;common_ty=armor_ty;
        common_p=armor_p*max(.01,detail.y)*sqrt(max(.001,mf_pattern_density)*2.0);
        common_pixel=armor_pixel*max(.01,detail.y);
    } else if(vessel_tag&&vessel_kind>=3.0) {
        vec2 size=vessel_size,uv=clamp(vessel_coordinates,vec2(0.0),vec2(1.0));
        float length_px=max(.10,size.x/size.y)*1014.0;
        float neck=min(36.0,length_px*.08),cap=min(253.0,max(1.0,(length_px-neck*2.0)*.40));
        vec2 p=vec2(1024.0+(uv.y-.5)*1014.0,(uv.x-.5)*length_px);
        float top=-length_px*.5+31.0+cap,bottom=length_px*.5-31.0-cap;
        float axial=p.y<top?(p.y-top)/cap:p.y>bottom?(p.y-bottom)/cap:0.0;
        float nx=(p.x-1024.0)/495.0;
        float depth=sqrt(max(.00001,1.0-min(1.0,nx*nx+axial*axial)));
        common_normal=normalize(vec3(axial*495.0/max(.0001,cap),-nx,depth));
        common_tx=normalize(vec3(common_normal.z,0.0,-common_normal.x));common_ty=normalize(cross(common_normal,common_tx));
        common_p=vec2(p.y,atan(-nx,max(.001,depth))*495.0)*(size.y/1014.0)*sqrt(max(.001,mf_pattern_density)*2.0);
        common_pixel=max(length(dFdx(common_p)),length(dFdy(common_p)));
        common_cap=clamp(abs(axial),0.0,.99999);common_finish=int(vessel_kind)-3;
    } else if(!tank_tagged||body_tag) {
        vec2 uv=tank_tagged?vec2(tag_u,UV.y-(UV.y>2.0?4.0:0.0)):UV;
        common_finish=tank_tagged?int(tag_kind):tank_finish;
        body_capsule=tank_tagged?UV.y<2.0:tank_capsule;
        float du=max(length(vec2(panel_dx.x,panel_dy.x)),.00000001),dv=max(length(vec2(panel_dx.y,panel_dy.y)),.00000001);
        // CUSTOM0 carries exact physical tank dimensions even at extreme zoom.
        bool metric_tank=tank_tagged&&tank_dimensions.x>0.0&&tank_dimensions.y>0.0;
        body_width=tank_tagged?(metric_tank?tank_dimensions.x:clamp(dv/du,.001,1000.0)):max(tank_size.x,.0001);
        body_height=tank_tagged?(metric_tank?tank_dimensions.y:1.0):max(tank_size.y,.0001);
        float radius=body_height*.5;
        body_local=metric_tank?frame_optical:(uv-vec2(.5))*vec2(body_width,-body_height);
        float neck=body_capsule?min(body_height*.036,body_width*.045):0.0;
        body_length=max(.0001,body_width-neck*2.0);
        body_cap=body_capsule?min(body_height*.24,body_length*.45):0.0;
        common_cap=body_cap>.00001?max(0.0,abs(body_local.x)-(body_length*.5-body_cap))/body_cap:0.0;
        common_cap=clamp(common_cap,0.0,.99999);
        float transverse=clamp(body_local.y/radius,-.99999,.99999);
        float depth=sqrt(max(.00001,1.0-transverse*transverse-common_cap*common_cap));
        common_normal=normalize(vec3(sign(body_local.x)*common_cap*radius/max(body_cap,.0001),transverse,depth));
        if(!body_capsule)common_normal=normalize(vec3(0.0,transverse*.48,1.0));
        common_tx=normalize(vec3(common_normal.z,0.0,-common_normal.x));common_ty=normalize(cross(common_normal,common_tx));
        common_p=vec2(body_local.x,atan(transverse,max(.001,depth))*radius)*sqrt(max(.001,mf_pattern_density)*2.0);
        common_pixel=max(length(dFdx(common_p)),length(dFdy(common_p)));
        if(!tank_tagged)common_pixel=max(common_pixel,1.0/max(16.0,tank_ppm*body_height)*.2);
    }
    vec3 common_color=vec3(0.0);
    if(common_finish>=0)common_color=tk_finish(common_finish,common_normal,common_tx,common_ty,common_p,common_pixel,common_cap);
)TANK4A");
    code.append(R"TANK4B(    // 0..13 engine/RCS, 14..22 battery, 23..30 CIWS, 31..39 laser, 50..58 KKV and 60..68 IR finishes share
    // this analytic hardware protocol with 70..83 fusion and spherical tanks.
    if(tank_tagged&&UV.x>=499.80&&UV.x<=666.20) {
        int ntr_material=int(round((UV.x-500.0)*.5));
        float slope_angle=(UV.x-(500.0+float(ntr_material)*2.0))/.125;
        if(ntr_material>=60&&ntr_material<=68){
            vec4 infrared_finish=mf_infrared_finish(ntr_material-60,UV.y,frame_optical,slope_angle);
            COLOR=vec4(infrared_finish.rgb*clamp(vertex_color.r,0.0,1.0),infrared_finish.a*vertex_color.a);
        }else if(ntr_material>=50&&ntr_material<=58){
            vec4 kkv_finish=mf_kkv_finish(ntr_material-50,UV.y,frame_optical,slope_angle);
            COLOR=vec4(kkv_finish.rgb*clamp(vertex_color.r,0.0,1.0),kkv_finish.a*vertex_color.a);
        }else if(ntr_material>=31&&ntr_material<=39){
            // Glass stays in the final ordered source-over pass. The hardware
            // decoder must preserve its Fresnel alpha instead of making it opaque.
            vec4 laser_finish=mf_laser_finish(ntr_material-31,UV.y,frame_optical,slope_angle);
            COLOR=vec4(laser_finish.rgb*clamp(vertex_color.r,0.0,1.0),laser_finish.a*vertex_color.a);
        }else{
            vec3 hardware;
            if(ntr_material>=70){
                float px=max(length(vec2(panel_dx.y,panel_dy.y)),length(vec2(panel_metres_dx.x,panel_metres_dy.x)));
                hardware=mf_fusion_finish(ntr_material,vec2(UV.y,frame_optical.x),frame_optical.y,px);
            }else{
                hardware=ntr_finish(ntr_material,UV.y,frame_optical,slope_angle,vertex_color.g);
            }
            hardware*=clamp(vertex_color.r,0.0,1.0);
            // Temperatures are encoded independently by each draw command.
            // Untagged hardware keeps G=B=1 and never enters this path.
            if((ntr_material<=13||ntr_material>=70)&&vertex_color.g<0.9999&&vertex_color.b<0.9999)hardware=mf_engine_heat(hardware,vertex_color.g*8192.0,vertex_color.b*8192.0,tank_dimensions);
            COLOR=vec4(hardware,vertex_color.a);
        }
    } else if(emissive_panel_tag) {
        float du=max(length(vec2(panel_dx.x,panel_dy.x)),0.000000001);
        float dv=max(length(vec2(panel_dx.y,panel_dy.y)),0.000000001);
        vec2 face_size=vec2(1.0,du/dv);
        float pixel=emissive_kind<=6.0?max(length(panel_metres_dx),length(panel_metres_dy)):max(length(panel_dx*face_size),length(panel_dy*face_size));
        float mask=pn_alpha(int(emissive_kind),clamp(vec2(emissive_u,UV.y),vec2(0.0),vec2(1.0)),face_size,pixel,frame_optical);
        // Tint is the CPU's actual thermal_emission result. Only geometry/
        // surface coverage is evaluated here; no second heat or glow source.
        COLOR=vertex_color*vec4(vec3(1.0),mask);
    } else if(emissive_vessel_tag) {
        float mask=nr_surface_alpha(int(emissive_vessel_kind),clamp(vessel_coordinates,vec2(0.0),vec2(1.0)),vessel_size,vessel_dx,vessel_dy);
        // Same reference silhouette as the cold vessel, including every neck,
        // rounded cap and inter-tank opening. Keep the real thermal tint.
        COLOR=vertex_color*vec4(vec3(1.0),mask);
    } else if(armor_tag) {
        vec3 armor_color=am_finish(prepared_armor_index,armor_normal,armor_tx,armor_ty,armor_p,armor_pixel,common_color);
        armor_color=vd_armor_fittings(armor_color,armor_p,prepared_armor_index,armor_pixel);
        COLOR=vec4(armor_color*clamp(vertex_color.r,0.0,1.0),vertex_color.a);
    } else if(vessel_tag) {
        vec4 surface=nr_surface(int(vessel_kind),clamp(vessel_coordinates,vec2(0.0),vec2(1.0)),vessel_size,vessel_dx,vessel_dy,common_color);
        COLOR=vec4(surface.rgb*clamp(vertex_color.r,0.0,1.0),surface.a*vertex_color.a);
    } else if(panel_tag) {
        vec2 panel_uv=clamp(vec2(panel_u,UV.y),vec2(0.0),vec2(1.0));
        float encoded_width=round(vertex_color.g*255.0)*256.0+round(vertex_color.b*255.0);
        float face_width=exp2(encoded_width/3072.0-12.0);
        float face_du=max(length(vec2(panel_dx.x,panel_dy.x)),0.000000001);
        float face_dv=max(length(vec2(panel_dx.y,panel_dy.y)),0.000000001);
        vec2 face_size=vec2(face_width,face_width*face_du/face_dv);
        float pixel=panel_kind<=6.0?max(length(panel_metres_dx),length(panel_metres_dy)):max(length(panel_dx*face_size),length(panel_dy*face_size));
        vec4 panel_color=pn_finish(int(panel_kind),panel_uv,face_size,pixel,frame_optical);
        COLOR=vec4(panel_color.rgb*clamp(vertex_color.r,0.0,1.0),panel_color.a*vertex_color.a);
    } else if(tank_tagged&&!body_tag) {
        COLOR=vertex_color;
    } else {
    float brightness=tank_tagged?clamp(vertex_color.r,0.0,1.0):tank_brightness;
    vec3 body_color=common_color;
    float fittings_pixel=max(length(dFdx(body_local)),length(dFdy(body_local)));
    body_color=vd_vessel_fittings(body_color,body_local,body_length,body_height,body_cap,fittings_pixel,false,common_finish);
    COLOR=vec4(body_color*brightness,vertex_color.a);
    }
#ifdef MF_AUTHORED_PLUME
    }
#endif
    }
}
)TANK4B");
    return code;
}();return value;}

Ref<Shader> shared_shader;
Ref<ShaderMaterial> canvas_material;
struct MaterialEntry {Ref<ShaderMaterial> material;uint64_t used=0;};
std::map<std::string,MaterialEntry> materials;
uint64_t serial=0;
const Catalog* armor_catalog=nullptr;uint64_t armor_epoch=0,armor_rid=0;
int finish_index(const Json& part){auto id=tank_material_id(part);int i=0;for(const auto& option:tank_material_options()){if(text(option,"id")==id)return i;++i;}return 0;}
}
Ref<ShaderMaterial> tank_surface_shader(const Json& part,const Json& definition,double ppm,double attenuation){
    if(!std::isfinite(ppm)||ppm<=0||!std::isfinite(attenuation))return {};
    double w=number(definition,"width"),h=number(definition,"height");if(!(w>0&&h>0))return {};
    int finish=finish_index(part);bool capsule=text(definition,"shape")=="capsule";
    double brightness=1-std::clamp(attenuation,0.,1.);
    const auto key=std::to_string(finish)+":"+std::to_string(w)+":"+std::to_string(h)+":"+std::to_string(capsule)+":"+std::to_string(ppm)+":"+std::to_string(brightness);
    auto found=materials.find(key);if(found!=materials.end()){found->second.used=++serial;return found->second.material;}
    if(shared_shader.is_null()){shared_shader.instantiate();shared_shader->set_code(String::utf8(surface_code().c_str()));}
    Ref<ShaderMaterial> material;material.instantiate();material->set_shader(shared_shader);
    material->set_shader_parameter("tank_size",Vector2(float(w),float(h)));material->set_shader_parameter("tank_finish",finish);
    material->set_shader_parameter("tank_capsule",capsule);material->set_shader_parameter("tank_brightness",brightness);material->set_shader_parameter("tank_ppm",ppm);
    if(materials.size()>=192){auto oldest=std::min_element(materials.begin(),materials.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});materials.erase(oldest);}
    materials.emplace(key,MaterialEntry{material,++serial});return material;
}
std::string tank_surface_shader_code(){return surface_code();}
Ref<ShaderMaterial> tank_surface_canvas_shader(){
    if(canvas_material.is_null()){
        if(shared_shader.is_null()){shared_shader.instantiate();shared_shader->set_code(String::utf8(surface_code().c_str()));}
        canvas_material.instantiate();canvas_material->set_shader(shared_shader);canvas_material->set_shader_parameter("tank_tagged",true);
        PackedColorArray spectrum;for(int i=0;i<128;++i){const auto emission=thermal_emission(500.+5500.*i/127.,.8);spectrum.push_back(Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity)));}canvas_material->set_shader_parameter("mf_engine_blackbody",spectrum);
    }
    return canvas_material;
}
void configure_armor_surface_shader(const Catalog& catalog){
    auto material=tank_surface_canvas_shader();const auto rid=material->get_rid().get_id();
    if(armor_catalog==&catalog&&armor_epoch==catalog.definition_epoch()&&armor_rid==rid)return;
    PackedColorArray base,detail;const auto options=armor_surface_materials(catalog);
    for(size_t i=0;i<99;++i){const auto item=i<options.size()?options[i]:ArmorSurfaceMaterial{};
        base.push_back(Color(item.base_rgb[0],item.base_rgb[1],item.base_rgb[2],item.roughness));
        detail.push_back(Color(float(item.kind),item.pattern_scale,item.carbon_contrast,float(item.reference_finish+1)));}
    material->set_shader_parameter("armor_base",base);material->set_shader_parameter("armor_detail",detail);
    armor_catalog=&catalog;armor_epoch=catalog.definition_epoch();armor_rid=rid;
}
void clear_tank_surface_shader_cache(){materials.clear();canvas_material.unref();shared_shader.unref();serial=0;}
}
