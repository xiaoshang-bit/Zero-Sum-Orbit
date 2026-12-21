shader_type canvas_item;
render_mode unshaded;

varying vec2 panel_point;
uniform vec3 drop;
uniform vec4 row0;
uniform vec4 row1;
uniform vec4 row2;
uniform vec4 row3;
uniform vec4 row4;
uniform vec4 row5;
uniform float bridge;
uniform float opacity;
uniform float softness;

void vertex(){
    // Local coordinates remain stable as the small painted region moves.
    panel_point=VERTEX;
}

float capsule(vec2 p,vec4 box){
    if(box.w<0.25) return 10000.0;
    vec2 d=abs(p-box.xy);
    d.x=max(0.0,d.x-max(0.0,box.z-box.w));
    return length(d)-box.w;
}
void fragment(){
    vec2 p=panel_point;
    float rows=min(min(capsule(p,row0),capsule(p,row1)),min(capsule(p,row2),capsule(p,row3)));
    rows=min(rows,min(capsule(p,row4),capsule(p,row5)));
    float orb=drop.z>0.25 ? length(p-drop.xy)-drop.z : 10000.0;
    // A smooth union rounds the neck where the pointer pulls away.
    float h=max(0.0,bridge-abs(orb-rows));
    float dist=min(orb,rows)-h*h/(4.0*max(bridge,0.001));
    // Widen the distance-field edge on the orb only. The menu background
    // and type never enter a blur pass. Keep a one-pixel AA edge in focus.
    float aa=max(0.65,0.55*fwidth(dist));
    float edge=mix(aa,max(aa,softness),smoothstep(-bridge,0.0,rows-orb));
    COLOR=vec4(1.0,1.0,1.0,opacity*(1.0-smoothstep(-edge,edge,dist)));
}
