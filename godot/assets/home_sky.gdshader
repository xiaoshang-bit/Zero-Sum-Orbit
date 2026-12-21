shader_type canvas_item;
render_mode unshaded;
uniform sampler2D disc : source_color, filter_linear_mipmap, repeat_disable;
uniform sampler2D clouds : filter_linear_mipmap, repeat_disable;
uniform vec2 resolution = vec2(1280.0,720.0);
uniform int body_kind = 0;
uniform float seed = 0.0;

// Static per-pixel grain. Avoid a time-dependent fullscreen noise pass.
float hash(vec2 p) {
    vec3 q=fract(vec3(p.xyx)*vec3(0.1031,0.1030,0.0973));
    q+=dot(q,q.yzx+33.33);
    return fract((q.x+q.y)*q.z);
}
float field(vec2 p) {
    vec2 i=floor(p),f=fract(p);
    f=f*f*(3.0-2.0*f);
    return mix(mix(hash(i),hash(i+vec2(1,0)),f.x),
               mix(hash(i+vec2(0,1)),hash(i+vec2(1,1)),f.x),f.y);
}
float stars(vec2 pos,float pitch,float scale) {
    vec2 cell=floor(pos/pitch)+vec2(seed,17.0+pitch);
    float power=hash(cell);
    vec2 offset=vec2(hash(cell+3.9),hash(cell+9.7))*0.84+0.08;
    vec2 d=(fract(pos/pitch)-offset)*pitch;
    float r2=dot(d,d);
    float radius=scale*(0.38+0.47*power);
    float core=exp(-r2/(radius*radius));
    float halo=exp(-r2/(radius*radius*13.0));
    return (core+0.10*halo*power)*(0.07+0.66*power*power)*smoothstep(0.46,0.65,power);
}
vec3 sky_color(vec2 uv) {
    float altitude=uv.y;
    // Slate blue in the zenith, clear azure through the midtones and a
    // pale, sunlit haze below. Subtle variations break up the long gradients.
    vec3 top=vec3(0.064,0.077,0.104);
    vec3 mid=vec3(0.161,0.300,0.457);
    vec3 low=vec3(0.256,0.533,0.800);
    vec3 bottom=vec3(0.517,0.818,0.946);
    float x=uv.x-0.52;
    float y=altitude-0.065*x*x;
    vec3 sky=mix(top,mid,smoothstep(-0.055,0.65,y));
    sky=mix(sky,low,smoothstep(0.45,0.89,y));
    sky=mix(sky,bottom,smoothstep(0.79,1.16,y));
    vec2 p=uv*vec2(6.5,3.5)+seed;
    float mist=field(p)*0.70+field(p*2.3)*0.30;
    return sky+(mist-0.5)*vec3(0.020,0.025,0.031);
}
void fragment() {
    vec2 px=UV*resolution;
    float scale=min(resolution.x/1280.0,resolution.y/720.0);
    float radius=201.0*scale;
    vec2 center=resolution*vec2(0.716,0.481);
    vec2 p=(px-center)/radius;
    float r=length(p);
    float edge=0.78/radius;
    vec3 sky=sky_color(UV);
    float glints=stars(px,62.0*scale,max(1.0,scale))+0.48*stars(px,43.0*scale,max(0.83,scale*0.82));
    glints*=0.82*(1.0-smoothstep(0.055,0.67,UV.y));
    vec3 color=sky+vec3(0.85,0.92,1.0)*glints*smoothstep(1.0,1.0+edge,r);
    // ORB2 is already an orthographic projection. Rotate the survey as
    // one disc and recover the hemisphere normal for the new light.
    float a=body_kind==0?-1.99:(body_kind==1?0.55:0.0);
    vec2 tex=vec2(0.5)+mat2(vec2(cos(a),sin(a)),vec2(-sin(a),cos(a)))*p*0.45454545;
    vec2 dx=dFdx(tex),dy=dFdy(tex);
    if(r<1.0+edge){
        vec3 sample_rgb=textureGrad(disc,tex,dx,dy).rgb;
        if(body_kind==1){
            float cloud=textureGrad(clouds,tex,dx,dy).r;
            sample_rgb=mix(sample_rgb,vec3(0.97,0.985,1.0),smoothstep(0.07,0.92,cloud)*0.86);
        }
        float luma=dot(sample_rgb,vec3(0.25,0.63,0.12));
        float level=body_kind==5?0.23:body_kind==1?0.36:body_kind==2?0.39:body_kind==3?0.53:body_kind==4?0.68:body_kind==7?0.61:0.57;
        vec3 n=vec3(p,sqrt(max(0.0,1.0-r*r)));
        float light=dot(n,normalize(vec3(-0.735,-0.60,0.37)));
        // Local albedo contrast follows the observed terrain.
        float detail=dot(textureGrad(disc,tex,dx*3.0,dy*3.0).rgb,vec3(0.25,0.63,0.12));
        float highpass=body_kind==1?0.0:clamp(luma-detail,-0.16,0.16);
        float contrast=(luma-level)*(body_kind==5?1.72:0.97)+0.86*highpass;
        if(body_kind==1)contrast=0.31*(luma-0.46);
        // Add transmitted surface radiance to foreground skylight in
        // approximately linear space. The night side contributes zero.
        float albedo=0.86+contrast-(body_kind==1?0.13:0.0);
        vec3 surface=vec3(albedo)+(body_kind==1?0.87:0.54)*(sample_rgb-vec3(luma));
        surface=clamp(surface,0.03,1.18);
        float phase=smoothstep(-0.24,0.73,light)*(0.68+0.32*max(0.0,light));
        float transmittance=1.0-0.93*smoothstep(0.29,0.88,UV.y);
        float visibility=(1.0-smoothstep(1.0-edge,1.0+edge,r))*phase*transmittance;
        vec3 incoming=surface*surface*vec3(0.92,0.985,1.0);
        color=sqrt(color*color+incoming*visibility);
        // Roll off highlights to retain the bright bands on Jupiter.
        vec3 high=max(color-vec3(0.86),vec3(0.0));
        color-=high*high/(high+vec3(0.185));
    }
    float grain=hash(floor(FRAGCOORD.xy))+hash(floor(FRAGCOORD.xy)+vec2(341,192))-1.0;
    COLOR=vec4(color+grain*0.026,1.0);
}
