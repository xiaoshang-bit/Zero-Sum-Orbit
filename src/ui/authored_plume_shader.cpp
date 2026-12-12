#include "authored_plume_shader.hpp"
namespace godot {
std::string authored_plume_shader_code(){return R"AUTHORED_PLUME(
varying vec4 mf_authored_rgba;
varying float mf_authored_level;
vec2 mf_authored_plume_point(vec2 original,vec4 source,float sine_scale,float delivered_level){
    float q=clamp(delivered_level,0.0,1.0);
    // Preserve the exact original float32 upload at the full-thrust baseline.
    if(q>=1.0)return original;
    float u=clamp(source.x/max(source.z,.000000000001)/.2,0.0,1.0);
    float blend=u*u*(3.0-2.0*u),radial=mix(1.0,q,blend);
    vec2 delta=source.xy*(vec2(q,radial)-vec2(1.0));
    return original+vec2(source.w*delta.x-sine_scale*delta.y,sine_scale*delta.x+source.w*delta.y);
}
)AUTHORED_PLUME";}
}
