#pragma once
#include <string>

namespace orbital_art {
inline int kind(const std::string& id) {
    constexpr const char* ids[]={"phobos","deimos","io","europa","ganymede","callisto","titan",
        "enceladus","triton","charon","eris","haumea","makemake","venus","jupiter","saturn",
        "uranus","neptune","earth","moon","mercury","mars","ceres","pluto"};
    int index=0;
    for(auto v:ids){++index;if(id==v)return index;}
    return 0;
}

inline const char* weather_code(){
    return R"WEATHER(
float reflectance(vec3 c){return dot(c,vec3(0.255,0.653,0.092));}

// Clouds have their own projected optical depth. Rigid drift carries the
// systems around the pole, with bounded, low-amplitude sheet deformation.
float orbital_clouds(vec2 p,float time){
    vec2 q=rot2(p,0.0045*time+0.017*sin(time*0.014)*sin(6.0*length(p)));
    vec2 phase=vec2(sin(time*0.021),cos(time*0.017));
    vec2 wind=vec2(fbm3(q*8.5+phase),fbm3(q*13.7-phase))-0.438;
    float mask=1.0-smoothstep(0.85,1.0,length(q));
    vec2 uv=0.5+vec2(q.x,-q.y)/2.2+0.011*wind*mask;
    float veil=texture(cloud_sheet,uv).r;
    float ripple=fbm3(q*143.0+wind*2.7)-0.44;
    return clamp(veil*(1.17+0.35*ripple),0.0,0.90);
}

vec3 grade_surface(int k,vec3 c,vec2 p){
    float v=reflectance(c);
    // Preserve each instrument's spatial structure. Neutral images are
    // tinted separately according to surface composition and observing band.
    if(k==1)return mix(c,vec3(v*1.02,v,v*0.97),0.31)*0.925;
    if(k==2)return mix(c,vec3(v*1.10,v*0.98,v*0.88),0.67)*0.695;
    if(k==3)return mix(vec3(v),c,1.12)*1.06;
    if(k==4){
        float salts=1.0-smoothstep(0.24,0.58,v);
        return mix(vec3(0.977,0.943,0.864),vec3(0.864,0.445,0.266),salts*0.81)*(0.28+0.91*v);
    }
    if(k==5)return c*vec3(1.13,1.10,1.05)+0.029;
    if(k==6)return vec3(1.08,1.015,0.941)*(0.091+1.29*v);
    if(k==7){
        // Cassini infrared windows expose muted terrain through Titan's haze.
        float mist=fbm3(p*vec2(4.0,19.0)+6.41)-0.44;
        vec3 haze=mix(vec3(0.56,0.321,0.145),vec3(0.984,0.779,0.452),0.31+0.67*v);
        return mix(haze,vec3(0.858,0.711,0.59),smoothstep(0.67,1.0,length(p))*0.46)+mist*0.044;
    }
    if(k==8)return mix(vec3(v),c,0.84)*vec3(1.05,1.12,1.16)+vec3(0.222,0.248,0.253);
    if(k==9)return vec3(1.035,0.955,0.922)*mix(vec3(v),c,0.60);
    if(k==10){
        float polar=smoothstep(0.48,0.94,p.y)*(1.0-smoothstep(0.20,0.56,v));
        return mix(vec3(v*1.01,v,v*0.99),vec3(0.34+v*0.60,0.138+v*0.61,0.077+v*0.61),polar*0.87);
    }
    if(k==14)return mix(c*vec3(1.0,0.975,0.9),vec3(0.99,0.895,0.74),0.30);
    if(k==15)return (c-0.42)*1.17+0.435;
    if(k==16)return (c-0.49)*1.28+0.527;
    if(k==17)return mix(c,vec3(0.57,0.786,0.813),0.37);
    if(k==18)return vec3(0.399,0.648,0.774)+(v-0.314)*vec3(0.85,0.857,0.736)+(c-vec3(v))*0.075;
    if(k==19)return c;
    if(k==20)return mix(c,vec3(v*1.024,v*1.008,v),0.58);
    if(k==21)return c*vec3(1.06,1.023,0.988);
    if(k==22)return mix(c,vec3(v),0.14)*1.05;
    if(k==23)return c*vec3(0.876,0.884,0.898);
    return c;
}
)WEATHER";
}
} // namespace orbital_art
