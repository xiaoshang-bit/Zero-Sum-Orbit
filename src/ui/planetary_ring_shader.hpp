#pragma once
namespace moonflight::planetary_rings {
inline const char* shader_code(){return R"MF(shader_type canvas_item;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
uniform float outer_km=480100.0;
uniform int band_count=0;
uniform vec4 bands[16];
uniform vec4 band_colors[16];
uniform bool icy=true;
uniform sampler2D radial_palette : filter_nearest, repeat_disable;
uniform vec2 shadow_dir=vec2(1.0,0.0);
uniform float shadow_width=0.0;
uniform float shadow_range=0.0;
uniform float shadow_strength=0.0;
float coverage(float r,float lo,float hi,float width){
    return clamp((min(r+width*.5,hi)-max(r-width*.5,lo))/width,0.0,1.0);
}
// The contiguous 1D pyramid is packed in 256-texel rows. Explicit
// addresses prevent unrelated radii from blending at a row boundary.
vec4 ring_texel(int index){
    return texelFetch(radial_palette,ivec2(index%256,index/256),0);
}
vec4 profile_level(float km,int level){
    int count=65536 >> level;
    float at=km*float(count)/65536.0-0.5;
    if(at<=-1.0 || at>=float(count))return vec4(0.0);
    int i=int(floor(at));
    int base=131072-2*count;
    vec4 a=ring_texel(base+clamp(i,0,count-1));
    vec4 b=ring_texel(base+clamp(i+1,0,count-1));
    if(i<0)a=vec4(0.0);
    if(i+1>=count)b=vec4(0.0);
    return mix(a,b,fract(at));
}
void fragment(){
    // Radius in planet-centered kilometers, strictly face-on.
    vec2 local=(uv_offset+UV*uv_scale)*2.0-1.0;
    float r=length(local)*outer_km;
    vec2 gradient=vec2(dFdx(r),dFdy(r));
    float footprint=max(abs(gradient.x)+abs(gradient.y),.001);
    if(r>outer_km)discard;
    float alpha=0.0,weight=0.0;
    vec3 color=vec3(0.0);
    if(icy && r>74491.0-2.0*footprint && r<136770.0+2.0*footprint){
        // Isotropic radial derivative keeps circular bands equally sharp
        // on the axes and diagonals. Blend adjacent levels as zoom changes.
        float lod=clamp(log2(max(1.0,length(gradient))),0.0,15.0);
        int level=int(lod);
        float km=r-74000.0;
        vec4 main_light=mix(profile_level(km,level),profile_level(km,level+1),fract(lod));
        color=main_light.rgb;
        alpha=main_light.a;
        weight=alpha;
    }
    // Analytic bands for the outer/diffuse rings and Uranus.
    for(int i=0;i<16;i++){
        if(i>=band_count)break;
        vec4 band=bands[i];
        float opacity=coverage(r,band.x,band.y,footprint)*(1.0-exp(-band.z));
        color+=band_colors[i].rgb*opacity;
        weight+=opacity;
        alpha=1.0-(1.0-alpha)*(1.0-opacity);
    }
    if(alpha<.000001)discard;
    color/=max(weight,.000001);
    vec2 direction=shadow_dir/max(length(shadow_dir),.00001),tangent=vec2(-direction.y,direction.x);
    float along=dot(local,direction),across=abs(dot(local,tangent));
    float width=max(shadow_width,.000001),penumbra=max(width*.07,.0001);
    float limb=sqrt(max(width*width-across*across,0.0));
    float shade=smoothstep(limb-penumbra,limb+penumbra,along)*(1.0-smoothstep(width-penumbra,width+penumbra,across));
    shade*=1.0-smoothstep(max(shadow_range*.8,width),max(shadow_range,width+.001),along);
    color*=1.0-.94*clamp(shadow_strength,0.0,1.0)*shade;
    COLOR=vec4(color,alpha);
}
)MF";}
}
