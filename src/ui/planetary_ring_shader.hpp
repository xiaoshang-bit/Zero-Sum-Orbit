#pragma once
namespace moonflight::planetary_rings {
inline const char* shader_code(){return R"MF(shader_type canvas_item;
uniform vec2 uv_offset=vec2(0.0);
uniform vec2 uv_scale=vec2(1.0);
uniform float outer_km=480100.0;
uniform int band_count=0;
uniform vec4 bands[16];
uniform vec4 band_colors[16];
uniform int gap_count=0;
uniform vec4 gaps[8];
uniform bool icy=true;
uniform sampler2D radial_palette : source_color, filter_linear_mipmap, repeat_disable;
uniform vec2 shadow_dir=vec2(1.0,0.0);
uniform float shadow_width=0.0;
uniform float shadow_range=0.0;
uniform float shadow_strength=0.0;
float coverage(float r,float lo,float hi,float width){
    return clamp((min(r+width*.5,hi)-max(r-width*.5,lo))/width,0.0,1.0);
}
float filtered_wave(float r,float frequency,float footprint,float phase){
    float bandwidth=footprint*frequency;
    return sin(r*frequency+phase)*exp(-.5*bandwidth*bandwidth);
}
void fragment(){
    vec2 local=(uv_offset+UV*uv_scale)*2.0-1.0;
    // Absolute top-down game world: concentric circles, with no tilt or depth.
    float depth=0.0;
    float radial=length(local);
    if(radial>1.0)discard;
    float r=radial*outer_km;
    float footprint=max(fwidth(r),.001);
    float opening=1.0;
    float alpha=0.0,weight=0.0;vec3 color=vec3(0.0);
    float structure=1.0;
    if(icy){
        // Filter away unresolved radial frequencies instead of aliasing them.
        structure=1.0+.10*filtered_wave(r,.004,footprint,.8)+.10*filtered_wave(r,.021,footprint,2.1)
            +.09*filtered_wave(r,.083,footprint,1.4)+.065*filtered_wave(r,.31,footprint,3.2)
            +.045*filtered_wave(r,1.17,footprint,.2)+.025*filtered_wave(r,3.7,footprint,2.8);
    }
    vec4 reference=vec4(0.0);
    if(icy&&r>=74491.0&&r<=136770.0){
        float palette_u=clamp((r-66900.0)/(140612.0-66900.0),0.0,1.0);
        reference=texture(radial_palette,vec2((palette_u*4095.0+0.5)/4096.0,0.5));
    }
    for(int i=0;i<16;i++){
        if(i>=band_count)break;
        vec4 band=bands[i];vec4 ink=band_colors[i];
        float center=(band.x+band.y)*.5,half_width=(band.y-band.x)*.5;
        float area=coverage(r,center-half_width,center+half_width,footprint);
        float density_alpha=1.0-exp(-band.z*structure/opening);
        if(icy&&r>=74491.0&&r<=136770.0){
            // Original high-resolution artwork supplies color, not geometry.
            // PDS bands and the explicit gaps below remain authoritative.
            if(reference.a>0.015)ink.rgb=reference.rgb;
            // Restore the authored main-ring density without filling the
            // low-depth Cassini division or strengthening the faint D/G/E rings.
            if(band.z>=0.1)density_alpha=max(density_alpha,reference.a*0.96);
        }
        float opacity=area*density_alpha;
        color+=ink.rgb*opacity;weight+=opacity;
        alpha=1.0-(1.0-alpha)*(1.0-opacity);
    }
    if(alpha<.000001)discard;
    for(int i=0;i<8;i++){
        if(i>=gap_count)break;
        alpha*=1.0-coverage(r,gaps[i].x,gaps[i].y,footprint);
    }
    color/=max(weight,.000001);
    if(icy)color*=clamp(1.0+0.45*(structure-1.0),.82,1.18);
    vec2 direction=shadow_dir/max(length(shadow_dir),.00001),tangent=vec2(-direction.y,direction.x);
    float along=dot(local,direction),across=length(vec2(dot(local,tangent),depth));
    float width=max(shadow_width,.000001),penumbra=max(width*.07,.0001);
    float limb=sqrt(max(width*width-across*across,0.0));
    float shade=smoothstep(limb-penumbra,limb+penumbra,along)*(1.0-smoothstep(width-penumbra,width+penumbra,across));
    shade*=1.0-smoothstep(max(shadow_range*.8,width),max(shadow_range,width+.001),along);
    color*=1.0-.94*clamp(shadow_strength,0.0,1.0)*shade;
    COLOR=vec4(color,alpha);
}
)MF";}
}
