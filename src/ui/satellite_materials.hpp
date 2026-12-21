#pragma once

// Only the unresolved dwarfs need invented local features. The ten moons
// use spacecraft data. Do not add a common crater or fracture stamp here.
namespace orbital_art {
inline const char* satellite_code(){
    return R"SATMAT(
vec3 dwarf_ice(int kind,vec2 p){
    // Irregular boundaries between deposits, stationary in body coordinates.
    vec2 q=p+vec2(fbm3(p*3.55+8.3),fbm3(p*4.9-2.4)-0.5)*0.21;
    float broad=fbm3(q*3.6+float(kind));
    float fractured=fbm3(q*17.0+vec2(broad,1.4*broad));
    float px=max(length(dFdx(p)),length(dFdy(p)));
    float fine=(fbm3(p*92.0)-0.44)*(1.0-smoothstep(0.002,0.009,px));
    if(kind==11){
        // Eris: a very bright, nearly neutral methane frost.
        float snow=smoothstep(0.15,0.69,0.74*broad+0.26*fractured);
        return mix(vec3(0.826,0.851,0.883),vec3(0.996,0.988,0.965),snow)+0.049*fine;
    }
    if(kind==12){
        // Haumea: high-albedo water ice with a single photometric red region.
        vec2 d=(q-vec2(0.52,-0.19))*vec2(1.02,1.29);
        float shade=length(d)+0.27*(fractured-0.46)+0.066*fine;
        float lenticula=(1.0-smoothstep(0.12,0.30,shade))*(0.50+0.40*fractured);
        vec3 ice=mix(vec3(0.635,0.678,0.704),vec3(0.996,0.98,0.958),0.54*broad+0.67*fractured);
        return mix(ice,vec3(0.52,0.31,0.218),lenticula)+0.085*fine;
    }
    // Makemake: muted red, optically heterogeneous volatile deposits.
    float frost=fbm3(vec2(q.x*4.0,q.y*10.0+2.0*broad));
    float ice=smoothstep(0.36,0.68,0.54*frost+0.32*broad+0.14*fractured);
    return mix(vec3(0.61,0.341,0.235),vec3(0.913,0.75,0.56),0.62*ice+0.43*fractured)+0.073*fine;
}
)SATMAT";
}
} // namespace orbital_art
