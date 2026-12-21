// Port of the supplied 尚鸿动画.html. Its optical field is premultiplied.
// The two SVG masks and the ray profile stay in the original 1000-unit space.
#pragma once
namespace godot::shang_hong {
constexpr char kShader[] = R"SH(
shader_type canvas_item;
render_mode unshaded;
uniform sampler2D field : filter_linear, repeat_enable;
uniform sampler2D profile : filter_linear, repeat_disable;
uniform sampler2D arc : filter_linear_mipmap, repeat_disable;
uniform sampler2D letters : filter_linear, repeat_disable;
uniform float scene_time;
uniform float clip_time;
uniform float level;
uniform float angle;
uniform float spread;
uniform float fold;
uniform float inside;
uniform float cool;
uniform float origin;
float saturate(float v){return clamp(v,0.,1.);}

float gauss(float x){return exp(-x*x);}
vec2 field_noise2(vec2 p){
  vec2 i=floor(p);
  vec2 f=fract(p);
  return texture(field,(i+f*f*(3.-2.*f)+.5)/256.).rg*2.-1.;
}
float field_noise(vec2 p){return field_noise2(p).x;}
float fbm(vec2 q) {
  return .53*field_noise(q)+.27*field_noise(q*2.15+17.9)+.135*field_noise(q*4.31-23.4)
         +.06*field_noise(q*9.9)+.035*field_noise(q*18.47+5.1);
}
vec2 radiusAt(float a) {
  vec4 r=texture(profile,vec2((.5+2047.*clamp(a,0.,1.))/2048.,.5));
  return 255.*(r.rb+r.ga/256.);
}

// 三组对向的衍射光，每一束均有渐细的亮芯、渐宽的散射层和微弱的色散。
float spike(vec2 p,vec2 axis,float phase) {
  float along=dot(p,axis);
  float u=abs(along);
  float v=dot(p,vec2(-axis.y,axis.x));
  float jitter=field_noise(vec2(.037*u,phase))*1.15;
  float strength=1.+.14*sign(along)*sin(phase);
  float w=(2.45+u*.019)*(1.+.08*jitter);
  float inner=gauss((v-.2*jitter)/w);
  float halo=gauss(v/(5.8+.041*u));
  float split=gauss((abs(v)-.058*u)/(2.+.009*u));
  float bands=.85+.15*field_noise(vec2(u*.063,phase+19.));
  return strength*bands*(inner*1.93+halo*.95+split*.084)
    *exp(-u*.0065)*(1.-smoothstep(300.,575.,u));
}
float star(vec2 p) {
  if(level<.0001) return 0.;
  vec2 q=p/(.315+.685*sqrt(level));
  float r=length(q);
  if(r>810.) return 0.;
  float theta=atan(q.y,q.x+.00001);

  float veins=pow(saturate(.5+.5*field_noise(39.*vec2(cos(theta),sin(theta)))),3.);
  float micro=pow(saturate(.5+.5*field_noise(157.*vec2(cos(theta),sin(theta)))),6.);
  float spokes=spike(q,vec2(.98629,-.16505),3.)+
               spike(q,vec2(.35021,-.93667),2.)*.91+
               spike(q,vec2(.63608,.77162),7.)*.81;
  float dust=1.+.22*fbm(q/65.)+.065*field_noise(q/6.);
  float corona=(.295*gauss(r/355.)+1.17*gauss(r/105.)+1.65*gauss(r/35.))*dust;
  corona+=1.02*(veins+.62*micro)*exp(-r*.018);
  float core=17.*gauss(r/13.7)+3.75*gauss(r/24.);
  return (level*(spokes+corona)+core*pow(level,.67))*(1.-smoothstep(580.,790.,r));
}

// 沿射线方向输运低频噪声，射流与星芒分别着色。
float plume(vec2 p, float front) {
  if(spread<=.0001 || p.y< -250.) return 0.;
  float rad=max(.01,length(p));
  float a=atan(p.x,p.y+.00001);
  float side=(angle-abs(a))*rad;
  if(side< -240.) return 0.;
  vec2 target=radiusAt(abs(a)/angle);
  float age=clip_time-1.79;
  float flow=1.-cool;
  float cut=1.-fold;
  float extra=(front-target.y)*pow(cut,1.42);
  float farR=target.y+extra;
  float nearR=inside*(target.x+.42*max(0.,extra));
  float stopR=farR+425.*cut+229.;
  if(rad>stopR)return 0.;

  // 只保留宽而缓的亮度起伏，流向噪声比横向噪声更缓，模拟长曝光的柔和拖影。
  float drift=rad*.0049-age*2.45;
  vec2 uv=vec2(a*5.45,drift);
  vec2 warp=field_noise2(uv*.68+vec2(.06*age,age*.58))*.38;
  float curl=.73*field_noise(uv+warp)+.27*field_noise(uv*2.04+warp+.3);
  float eddy=.68*field_noise(uv*2.15+warp*1.17)+.32*field_noise(uv*3.9+warp);
  float fog=.67*field_noise(vec2(a*2.95,drift*.57)+warp*.63)+.33*curl;
  float waves=field_noise(vec2(a*8.5,drift*.5)+warp*.33);
  float edgeJitter=(curl*.68+eddy*.46)*min(rad*.039,25.)*flow;
  float outerJitter=(curl*.68+waves*.24)*min(farR*.19,86.)*cut*cut;
  float lateral=side+edgeJitter;
  float endD=farR-rad+outerJitter;
  float startD=rad-nearR+curl*inside*flow*13.;
  float d=min(lateral,endD);
  if(inside>.0001) d=min(d,startD);

  // 光越向外扩散，光束边缘越软。收束时逐步恢复原始弧线的清晰轮廓。
  float e=.65+flow*min(5.2+rad*.055,44.);
  float sides=smoothstep(-1.4*e,e*1.1,lateral);
  float tailWidth=.65+cut*min(farR*.55,253.)+flow*25.;
  float tail=smoothstep(-tailWidth,tailWidth,endD);
  float head=smoothstep(-.66-43.*flow,.66+42.*flow,startD);
  float mask=tail*sides*mix(1.,head,smoothstep(0.,.14,inside));

  float rim=gauss((lateral-.2*e)/(2.+e*.65));
  float veil=gauss(lateral/(9.+e*1.45));
  float falloff=1./(1.+pow(rad*.00535,1.34));
  float density=1.+(.24*fog+.102*waves+.05*eddy)*smoothstep(15.,380.,rad);
  float radiant=(.67+.34*gauss(a/.37))*(.14+3.28*falloff)*density;
  float ribbons=(rim*2.28+veil*1.88)*(.135+falloff)*(1.+.17*curl);
  float light=radiant*mask+ribbons*tail*head;
  light+=.13*tail*head*exp(-max(-lateral,0.)/54.);
  float afterglow=.49*exp(-abs(d)/21.)+.12*exp(-abs(d)/48.);
  float condense=smoothstep(.63,1.,fold);
  light=mix(light,mask*(2.32+.12*fog+.72*gauss((rad-nearR)/50.))+afterglow,condense);
  light=mix(light,mask*3.47+.4*exp(-abs(d)/8.),cool);
  light*=smoothstep(-232.,-94.,side)*(1.-smoothstep(stopR-121.,stopR,rad));
  return max(0.,light)*spread;
}
vec4 optics(vec2 point, float front) {

  float source=star(point);
  float flame=plume(point-vec2(0.,origin),front);
  float emission=source+flame;
  // 在映射到屏幕色域之前叠加辐射，保留白热光心和红色光晕间的层次。
  vec3 energy=vec3(emission*1.02,
             .029*source+.055*flame+.0135*emission*emission,
             .061*source+.024*flame+.013*emission*emission);
  vec3 color=1.-exp(-energy);
  return vec4(color,1.-exp(-1.48*emission));
}

vec3 sky_stop(vec3 base, float blue, float amount) {
    vec3 color=mix(base*blue,vec3(255.),amount)+vec3(-12.,8.,33.)*sin(amount*PI);
    return clamp(floor(color+.5)/255.,vec3(0.),vec3(1.));
}
vec3 background(float t, float r) {
    if (t < 5.04) return vec3(0.);
    if (t >= 8.23) return vec3(1.);
    float blue=smoothstep(5.04,6.85,t);
    vec3 c0=sky_stop(vec3(11.,44.,94.),blue,smoothstep(6.98,8.02,t));
    vec3 c1=sky_stop(vec3(6.,27.,66.),blue,smoothstep(7.04,8.10,t));
    vec3 c2=sky_stop(vec3(2.,12.,35.),blue,smoothstep(7.12,8.18,t));
    vec3 c3=sky_stop(vec3(1.,6.,21.),blue,smoothstep(7.16,8.23,t));
    if (r < .34) return mix(c0,c1,r/.34);
    if (r < .74) return mix(c1,c2,(r-.34)/.4);
    return mix(c2,c3,(r-.74)/.26);
}
float arc_at(vec2 p) {
    return texture(arc, p/120.+.5).a;
}
void fragment() {
    vec2 viewport_size=1./SCREEN_PIXEL_SIZE;
    vec2 size=viewport_size*1000./min(viewport_size.y,viewport_size.x/.79);
    vec2 point=(UV-.5)*size;
    float t=scene_time;
    vec3 rgb=background(t,length(point)/(.53*length(size)));
    // Both black arcs are already behind the light as the sky turns blue.
    if (t>5.04) {
        float u=saturate((t-8.32)/.96);
        float lift=u*u*u*(10.+u*(6.*u-15.));
        float y_final=-(49.+40.7)*.92*.5;
        vec2 p=(point-vec2(0.,mix(54.,y_final,lift)))/(3.1*mix(1.,.92,lift));
        rgb*=1.-arc_at(vec2(p.y,17.11-abs(p.x)));
        rgb=mix(rgb,vec3(240.,103.,86.)/255.,arc_at(p)*smoothstep(4.65,4.96,clip_time));
        float rise=smoothstep(8.93,9.54,t);
        if (rise>0.) {
            float top=y_final+(3.1*56.32+49.)*.92+18.*(1.-rise);
            vec2 local=(point-vec2(0.,top))/.92+vec2(202.5,2.);
            // Resolve the thin strokes at four samples per pixel. Using the
            // last mip texel outside the bounds would smear the final G.
            vec2 uv=local/vec2(405.,46.);
            vec2 d=.25*fwidth(uv);
            float ink=texture(letters,uv-d).a+texture(letters,uv+d).a
                     +texture(letters,uv+vec2(-d.x,d.y)).a+texture(letters,uv+vec2(d.x,-d.y)).a;
            rgb*=1.-.25*rise*ink;
        }
    }
    float opacity=1.-smoothstep(4.78,5.26,clip_time);
    if (opacity>0. && (level>.00012 || spread>0.)) {
        float reach=1.-pow(1.-saturate((clip_time-1.79)/.57),1.32);
        vec4 light=optics(point,max(size.x*.59,size.y*.73)*reach);
        rgb=rgb*(1.-light.a*opacity)+light.rgb*opacity;
    }
    COLOR=vec4(rgb,1.);
}
)SH";
}
