#include "procedural_material_shader.hpp"
#include "core/packages.hpp"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/variant/color.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <array>
#include <set>
#include <stdexcept>

namespace godot {
namespace {
using namespace moonflight;
const char* shader_prelude=R"MF(shader_type canvas_item;
render_mode unshaded;
uniform float mf_light_degrees = -48.0;
const float MF_PI = 3.141592653589793;
struct MFVector { vec3 q; vec3 tile_q; vec2 du; vec2 dv; float h; float has_h; };
struct MFSurface { vec4 rgba; float h; float roughness; float relief; };
MFVector mf_vector(vec3 mf_q) {
    MFVector mf_r; mf_r.q=mf_q; mf_r.tile_q=mf_q; mf_r.du=vec2(0.0); mf_r.dv=vec2(0.0);
    mf_r.h=0.5; mf_r.has_h=0.0; return mf_r;
}
MFVector mf_coordinate(vec2 mf_uv) {
    MFVector mf_r=mf_vector(vec3(mf_uv,0.0));
    mf_r.tile_q.xy=fract(mf_uv); mf_r.du=vec2(1.0,0.0); mf_r.dv=vec2(0.0,1.0); return mf_r;
}
MFSurface mf_fallback() {
    MFSurface mf_s; mf_s.rgba=vec4(0.12,0.12,0.12,1.0);
    mf_s.h=0.5; mf_s.roughness=1.0; mf_s.relief=0.0; return mf_s;
}
vec2 mf_rotate(vec2 mf_q,float mf_a) {
    return vec2(mf_q.x*cos(mf_a)-mf_q.y*sin(mf_a),mf_q.x*sin(mf_a)+mf_q.y*cos(mf_a));
}
MFVector mf_mapping(MFVector mf_v,vec2 mf_scale,vec2 mf_at,float mf_angle) {
    mf_v.q.xy=mf_rotate(mf_v.q.xy*mf_scale,mf_angle)+mf_at;
    mf_v.tile_q.xy=mf_rotate(mf_v.tile_q.xy*mf_scale,mf_angle)+mf_at;
    mf_v.du=mf_rotate(mf_v.du*mf_scale,mf_angle);
    mf_v.dv=mf_rotate(mf_v.dv*mf_scale,mf_angle); return mf_v;
}
float mf_hash(ivec2 mf_cell,int mf_seed) {
    uint mf_bits=uint(mf_cell.x)*uint(374761393)^uint(mf_cell.y)*uint(668265263)^uint(mf_seed)*uint(1274126177);
    mf_bits=(mf_bits^(mf_bits>>uint(13)))*uint(1274126177);
    return float(mf_bits^(mf_bits>>uint(16)))/4294967295.0;
}
vec2 mf_smoother(vec2 mf_q) { return mf_q*mf_q*mf_q*(mf_q*(mf_q*6.0-15.0)+10.0); }
float mf_value_noise(vec2 mf_q,int mf_seed) {
    ivec2 mf_cell=ivec2(floor(mf_q)); vec2 mf_f=mf_smoother(fract(mf_q));
    return mix(mix(mf_hash(mf_cell,mf_seed),mf_hash(mf_cell+ivec2(1,0),mf_seed),mf_f.x),
               mix(mf_hash(mf_cell+ivec2(0,1),mf_seed),mf_hash(mf_cell+ivec2(1,1),mf_seed),mf_f.x),mf_f.y);
}
float mf_noise(vec2 mf_q,float mf_scale,float mf_detail,float mf_seed) {
    mf_q*=mf_scale; mf_q=vec2(0.8*mf_q.x-0.6*mf_q.y,0.6*mf_q.x+0.8*mf_q.y);
    float mf_total=0.0; float mf_sum=0.0; float mf_weight=1.0;
    for(int mf_octave=0;mf_octave<5;mf_octave++) {
        if(float(mf_octave)>=mf_detail) { break; }
        mf_sum+=mf_value_noise(mf_q,int(mf_seed)+mf_octave)*mf_weight;
        mf_total+=mf_weight; mf_weight*=0.5;
        mf_q=2.0*vec2(0.8*mf_q.x-0.6*mf_q.y,0.6*mf_q.x+0.8*mf_q.y)+vec2(17.17,9.23);
    }
    return mf_sum/max(mf_total,0.00001);
}
float mf_voronoi(vec2 mf_q,float mf_scale,float mf_seed) {
    mf_q*=mf_scale; ivec2 mf_cell=ivec2(floor(mf_q)); float mf_best=4.0;
    for(int mf_j=-1;mf_j<=1;mf_j++) { for(int mf_i=-1;mf_i<=1;mf_i++) {
        ivec2 mf_at=mf_cell+ivec2(mf_i,mf_j);
        vec2 mf_point=vec2(mf_at)+vec2(mf_hash(mf_at,int(mf_seed)),mf_hash(mf_at,int(mf_seed)+9));
        mf_best=min(mf_best,length(mf_q-mf_point));
    } }
    return clamp(mf_best,0.0,1.0);
}
int mf_mod(int mf_x,int mf_n) { return ((mf_x%mf_n)+mf_n)%mf_n; }
float mf_periodic_noise(vec2 mf_q,int mf_seed,int mf_period) {
    ivec2 mf_cell=ivec2(floor(mf_q)); vec2 mf_f=mf_smoother(fract(mf_q));
    ivec2 mf_a=ivec2(mf_mod(mf_cell.x,mf_period),mf_mod(mf_cell.y,mf_period));
    ivec2 mf_b=ivec2(mf_mod(mf_cell.x+1,mf_period),mf_mod(mf_cell.y+1,mf_period));
    return mix(mix(mf_hash(mf_a,mf_seed),mf_hash(ivec2(mf_b.x,mf_a.y),mf_seed),mf_f.x),
               mix(mf_hash(ivec2(mf_a.x,mf_b.y),mf_seed),mf_hash(mf_b,mf_seed),mf_f.x),mf_f.y);
}
// Designed patterns retain their intentional period. Random fields above never
// wrap material coordinates or cells. These patterns still evaluate per pixel.
float mf_pattern_raw(int mf_kind,vec2 mf_q,float mf_scale,float mf_seed,float mf_p0,float mf_p1) {
    mf_q=fract(mf_q); int mf_n=max(1,int(floor(mf_scale+0.5))); vec2 mf_at=mf_q*float(mf_n);
    if(mf_kind==0) {
        float mf_a=mf_p0*MF_PI/180.0;
        vec2 mf_cycles=floor(vec2(float(mf_n)*cos(mf_a),float(mf_n)*sin(mf_a))+vec2(0.5));
        return 0.5+0.5*sin((dot(mf_q,mf_cycles)+mf_p1*mf_periodic_noise(mf_at,int(mf_seed),mf_n))*2.0*MF_PI);
    }
    if(mf_kind==1) {
        int mf_rows=max(2,int(floor(float(mf_n)*0.5+0.5))*2);
        int mf_row=int(floor(mf_q.y*float(mf_rows)));
        float mf_x=mf_at.x+float(mf_row%2)*mf_p1; vec2 mf_f=fract(vec2(mf_x,mf_q.y*float(mf_rows)));
        float mf_edge=min(min(mf_f.x,1.0-mf_f.x),min(mf_f.y,1.0-mf_f.y));
        return mf_edge<mf_p0?0.12:0.62+0.35*mf_hash(ivec2(mf_mod(int(floor(mf_x)),mf_n),mf_row%mf_rows),int(mf_seed));
    }
    if(mf_kind==2) {
        int mf_count=max(2,int(floor(float(mf_n)*0.5+0.5))*2);
        ivec2 mf_cell=ivec2(floor(mf_q*float(mf_count))); return (mf_cell.x+mf_cell.y)%2==0?0.18:0.86;
    }
    float mf_a=mf_p0*MF_PI/180.0;
    if(mf_p1!=0.0) { return length(sin(MF_PI*(mf_q-vec2(0.5))))/sqrt(2.0); }
    vec2 mf_direction=floor(vec2(cos(mf_a),sin(mf_a))+vec2(0.5));
    return 0.5-0.5*cos(2.0*MF_PI*dot(mf_q,mf_direction));
}
float mf_pattern(int mf_kind,MFVector mf_c,vec2 mf_uv,float mf_scale,float mf_seed,float mf_p0,float mf_p1) {
    mf_c.q=mf_c.tile_q;
    vec2 mf_a=abs(mf_c.du-round(mf_c.du)); vec2 mf_b=abs(mf_c.dv-round(mf_c.dv));
    if(max(max(mf_a.x,mf_a.y),max(mf_b.x,mf_b.y))<0.000001) {
        return mf_pattern_raw(mf_kind,mf_c.q.xy,mf_scale,mf_seed,mf_p0,mf_p1);
    }
    vec2 mf_f=mf_smoother(fract(mf_uv));
    return mix(mix(mf_pattern_raw(mf_kind,mf_c.q.xy,mf_scale,mf_seed,mf_p0,mf_p1),
                   mf_pattern_raw(mf_kind,mf_c.q.xy-mf_c.du,mf_scale,mf_seed,mf_p0,mf_p1),mf_f.x),
               mix(mf_pattern_raw(mf_kind,mf_c.q.xy-mf_c.dv,mf_scale,mf_seed,mf_p0,mf_p1),
                   mf_pattern_raw(mf_kind,mf_c.q.xy-mf_c.du-mf_c.dv,mf_scale,mf_seed,mf_p0,mf_p1),mf_f.x),mf_f.y);
}
vec4 mf_program_texel(sampler2D mf_program,int mf_node,int mf_slot) {
    int mf_index=mf_node*7+mf_slot; return texelFetch(mf_program,ivec2(mf_index%256,mf_index/256),0);
}
vec4 mf_color_program(sampler2D mf_program,vec2 mf_uv,bool mf_repeat) {
    if(!mf_repeat&&(mf_uv.x<0.0||mf_uv.y<0.0||mf_uv.x>1.0||mf_uv.y>1.0)) { return vec4(0.0); }
    if(mf_repeat) { mf_uv=fract(mf_uv); }
    int mf_node=0;
    for(int mf_depth=0;mf_depth<11;mf_depth++) {
        vec4 mf_control=mf_program_texel(mf_program,mf_node,0); int mf_axis=int(mf_control.x);
        if(mf_axis==0) {
            vec4 mf_bounds=mf_program_texel(mf_program,mf_node,2);
            vec2 mf_f=clamp((mf_uv-mf_bounds.xy)/max(mf_bounds.zw-mf_bounds.xy,vec2(0.0000001)),vec2(0.0),vec2(1.0));
            vec4 mf_rgba=mix(mix(mf_program_texel(mf_program,mf_node,3),mf_program_texel(mf_program,mf_node,4),mf_f.x),
                             mix(mf_program_texel(mf_program,mf_node,6),mf_program_texel(mf_program,mf_node,5),mf_f.x),mf_f.y);
            mf_rgba.a=clamp(mf_rgba.a,0.0,1.0);
            mf_rgba.rgb=mf_rgba.a>0.0000001?clamp(mf_rgba.rgb,vec3(0.0),vec3(mf_rgba.a))/mf_rgba.a:vec3(0.0);
            return mf_rgba;
        }
        vec4 mf_children=mf_program_texel(mf_program,mf_node,1); int mf_child=0;
        if(mf_axis==1) { mf_child=mf_uv.x<mf_control.y?0:1; }
        else if(mf_axis==2) { mf_child=mf_uv.y<mf_control.z?0:1; }
        else { mf_child=mf_uv.y<mf_control.z?(mf_uv.x<mf_control.y?0:1):(mf_uv.x<mf_control.y?3:2); }
        mf_node=int(mf_children[mf_child]);
    }
    return vec4(0.0);
}
// Compatibility for saved bitmap assets. Fetch encoded-sRGB bytes as data and
// interpolate premultiplied RGBA, preserving color at transparent borders.
vec4 mf_legacy_image(sampler2D mf_bitmap,vec2 mf_uv,bool mf_repeat) {
    if(!mf_repeat&&(mf_uv.x<0.0||mf_uv.y<0.0||mf_uv.x>1.0||mf_uv.y>1.0)) { return vec4(0.0); }
    if(mf_repeat) { mf_uv=fract(mf_uv); }
    ivec2 mf_size=textureSize(mf_bitmap,0); vec2 mf_q=mf_uv*vec2(mf_size)-vec2(0.5);
    ivec2 mf_cell=ivec2(floor(mf_q)); vec2 mf_f=fract(mf_q); vec4 mf_rgba=vec4(0.0);
    for(int mf_j=0;mf_j<2;mf_j++) { for(int mf_i=0;mf_i<2;mf_i++) {
        ivec2 mf_at=mf_cell+ivec2(mf_i,mf_j);
        if(mf_repeat) { mf_at=ivec2(mf_mod(mf_at.x,mf_size.x),mf_mod(mf_at.y,mf_size.y)); }
        else { mf_at=clamp(mf_at,ivec2(0),mf_size-ivec2(1)); }
        vec4 mf_sample=texelFetch(mf_bitmap,mf_at,0);mf_sample.rgb*=mf_sample.a;
        float mf_weight=(mf_i==1?mf_f.x:1.0-mf_f.x)*(mf_j==1?mf_f.y:1.0-mf_f.y);
        mf_rgba+=mf_sample*mf_weight;
    } }
    mf_rgba.rgb=mf_rgba.a>0.0000001?clamp(mf_rgba.rgb/mf_rgba.a,vec3(0.0),vec3(1.0)):vec3(0.0);
    mf_rgba.a=clamp(mf_rgba.a,0.0,1.0); return mf_rgba;
}
)MF";

struct Parameter { std::string name; Variant value; };
struct Program { std::string code; std::vector<Parameter> parameters; };
struct CachedShader { std::string code; Ref<Shader> shader; uint64_t used=0; };
struct CachedAsset { Json asset; Ref<ImageTexture> texture; uint64_t used=0; };
std::vector<CachedShader> shader_cache;
std::vector<CachedAsset> asset_cache;
uint64_t cache_clock=0;

int base64_digit(unsigned char digit){if(digit>='A'&&digit<='Z')return digit-'A';if(digit>='a'&&digit<='z')return digit-'a'+26;if(digit>='0'&&digit<='9')return digit-'0'+52;return digit=='+'?62:digit=='/'?63:-1;}
Ref<ImageTexture> legacy_asset_texture(const Json& asset) {
    for(auto& cached:asset_cache)if(cached.asset==asset){cached.used=++cache_clock;return cached.texture;}
    int width=int(number(asset,"width")),height=int(number(asset,"height"));
    if(width<1||height<1||width>512||height>512)throw std::invalid_argument("Invalid bitmap dimensions");
    const auto& encoded=asset.at("pixels").get_ref<const std::string&>();size_t count=size_t(width)*size_t(height)*4;
    if(encoded.size()!=((count+2)/3)*4)throw std::invalid_argument("Invalid bitmap byte count");
    PackedByteArray bytes;bytes.resize(int64_t(count));auto* raw=bytes.ptrw();size_t offset=0;
    for(size_t index=0;index<encoded.size();index+=4){uint32_t bits=0;
        for(size_t part=0;part<4;++part){int digit=encoded[index+part]=='='?0:base64_digit(static_cast<unsigned char>(encoded[index+part]));if(digit<0)throw std::invalid_argument("Invalid bitmap base64");bits|=uint32_t(digit)<<(18-int(part)*6);}
        for(int shift:{16,8,0})if(offset<count)raw[offset++]=uint8_t((bits>>shift)&255);
    }
    auto image=Image::create_from_data(width,height,false,Image::FORMAT_RGBA8,bytes);auto texture=ImageTexture::create_from_image(image);
    if(asset_cache.size()>=12){auto oldest=std::min_element(asset_cache.begin(),asset_cache.end(),[](const auto& a,const auto& b){return a.used<b.used;});asset_cache.erase(oldest);}
    asset_cache.push_back({asset,texture,++cache_clock});return texture;
}

Ref<ImageTexture> asset_program_texture(const Json& asset) {
    for(auto& cached:asset_cache)if(cached.asset==asset){cached.used=++cache_clock;return cached.texture;}
    const auto& nodes=asset.at("nodes");
    if(nodes.empty()||nodes.size()>8191)throw std::invalid_argument("Invalid procedural color program size");
    auto image=Image::create_empty(256,int((nodes.size()*7+255)/256),false,Image::FORMAT_RGBAF);
    auto put=[&](size_t node,int slot,const std::array<double,4>& values){size_t at=node*7+size_t(slot);image->set_pixel(int(at%256),int(at/256),Color(float(values[0]),float(values[1]),float(values[2]),float(values[3])));};
    std::vector<bool> visited(nodes.size());
    std::function<void(size_t,std::array<double,4>,int)> visit=[&](size_t index,std::array<double,4> bounds,int depth){
        if(index>=nodes.size()||visited[index]||depth>10)throw std::invalid_argument("Invalid procedural color program tree");
        visited[index]=true;const auto& node=nodes[index];put(index,2,bounds);
        if(node.contains("coeff")){
            if(!node["coeff"].is_array()||node["coeff"].size()!=16)throw std::invalid_argument("Invalid procedural color coefficients");
            put(index,0,{0,0,0,0});for(size_t corner=0;corner<4;++corner){std::array<double,4> rgba;for(size_t channel=0;channel<4;++channel)rgba[channel]=node["coeff"][corner*4+channel].get<double>()/255.;put(index,int(corner)+3,rgba);}return;
        }
        auto key=text(node,"axis");int axis=key=="x"?1:key=="y"?2:key=="xy"?3:0;
        if(!axis||!node.contains("children")||node["children"].size()!=size_t(axis==3?4:2))throw std::invalid_argument("Invalid procedural color split");
        double sx=axis==3?node["at"][0].get<double>():axis==1?node["at"].get<double>():0;
        double sy=axis==3?node["at"][1].get<double>():axis==2?node["at"].get<double>():0;
        put(index,0,{double(axis),sx,sy,0});std::array<double,4> children{};
        for(size_t child=0;child<node["children"].size();++child){size_t next=node["children"][child].get<size_t>();children[child]=double(next);auto region=bounds;
            if(axis==1){if(child==0)region[2]=sx;else region[0]=sx;}
            else if(axis==2){if(child==0)region[3]=sy;else region[1]=sy;}
            else {bool right=child==1||child==2,bottom=child>=2;if(right)region[0]=sx;else region[2]=sx;if(bottom)region[1]=sy;else region[3]=sy;}
            visit(next,region,depth+1);
        }put(index,1,children);
    };
    visit(0,{0,0,1,1},0);auto texture=ImageTexture::create_from_image(image);
    if(asset_cache.size()>=12){auto oldest=std::min_element(asset_cache.begin(),asset_cache.end(),[](const auto& a,const auto& b){return a.used<b.used;});asset_cache.erase(oldest);}
    asset_cache.push_back({asset,texture,++cache_clock});return texture;
}

Color parse_color(const std::string& text_value){return Color::html(String::utf8(text_value.c_str()));}
Program compile(const Json& graph,bool textures) {
    auto order=validate_material_graph(graph),types=material_node_types();
    std::map<std::string,const Json*> source;for(const auto& node:graph.at("nodes"))source.emplace(text(node,"id"),&node);
    std::set<std::string> needed;
    std::function<void(const std::string&)> visit=[&](const std::string& id){if(!needed.insert(id).second)return;for(const auto& link:graph.at("links"))if(text(link,"to")==id)visit(text(link,"from"));};
    for(const auto& node:graph.at("nodes"))if(text(node,"type")=="output")visit(text(node,"id"));
    Program program;std::string declarations,functions;std::map<std::string,std::string> names;std::string output;
    size_t index=0;
    for(const auto& id_json:order){auto id=id_json.get<std::string>();if(!needed.count(id))continue;
        const auto& node=*source.at(id);auto kind=text(node,"type");auto params=types.at(kind).at("params");const auto overrides=node.value("params",Json::object());for(const auto& p:overrides.items())params[p.key()]=p.value();
        auto name="mf_node_"+std::to_string(index++);names[id]=name;
        auto input=[&](const std::string& socket,const std::string& fallback){for(const auto& link:graph.at("links"))if(text(link,"to")==id&&text(link,"input")==socket)return names.at(text(link,"from"))+"(mf_uv)";return fallback;};
        auto uniform=[&](const std::string& key){auto uniform_name=name+"_"+key;auto value=params.at(key);
            if(value.is_number()){declarations+="uniform float "+uniform_name+";\n";program.parameters.push_back({uniform_name,value.get<double>()});}
            else {declarations+="uniform vec4 "+uniform_name+";\n";program.parameters.push_back({uniform_name,parse_color(value.get<std::string>())});}
            return uniform_name;
        };
        std::string result_type,body;
        const std::string coordinate="mf_coordinate(mf_uv)",normal="mf_vector(vec3(0.0,0.0,1.0))";
        if(kind=="coordinate"){result_type="MFVector";body="return "+coordinate+";";}
        else if(kind=="vector"){result_type="MFVector";auto x=uniform("x"),y=uniform("y"),z=uniform("z");body="return mf_vector(vec3("+x+","+y+","+z+"));";}
        else if(kind=="mapping"){result_type="MFVector";auto sx=uniform("scaleX"),sy=uniform("scaleY"),x=uniform("locationX"),y=uniform("locationY"),a=uniform("rotationDeg");body="return mf_mapping("+input("vector",coordinate)+",vec2("+sx+","+sy+"),vec2("+x+","+y+"),"+a+"*MF_PI/180.0);";}
        else if(kind=="noise"||kind=="voronoi"){result_type="float";auto scale=uniform("scale"),seed=uniform("seed"),c=input("vector",coordinate);body="MFVector mf_c="+c+";return mf_"+kind+"(mf_c.q.xy,"+scale+",";if(kind=="noise")body+=uniform("detail")+",";body+=seed+");";}
        else if(kind=="wave"||kind=="brick"||kind=="checker"||kind=="gradient"){
            result_type="float";int variant=kind=="wave"?0:kind=="brick"?1:kind=="checker"?2:3;
            auto scale=params.contains("scale")?uniform("scale"):"1.0",seed=params.contains("seed")?uniform("seed"):"17.0";
            auto p0=kind=="wave"||kind=="gradient"?uniform("angle"):kind=="brick"?uniform("mortar"):"0.0";
            auto p1=kind=="wave"?uniform("distortion"):kind=="brick"?uniform("offset"):kind=="gradient"?uniform("radial"):"0.0";
            body="return mf_pattern("+std::to_string(variant)+","+input("vector",coordinate)+",mf_uv,"+scale+","+seed+","+p0+","+p1+");";
        }
        else if(kind=="image"){
            result_type="vec4";auto asset_id=text(params,"assetId");
            if(asset_id.empty()){body="return vec4(0.0);";}
            else {if(!graph.contains("assets")||!graph["assets"].contains(asset_id))throw std::invalid_argument("Missing image program");const auto& asset=graph["assets"][asset_id];bool procedural=text(asset,"format")=="procedural-color-field-v1";
                auto parameter=name+"_program";declarations+="uniform sampler2D "+parameter+" : filter_nearest, repeat_disable;\n";
                if(textures)program.parameters.push_back({parameter,procedural?asset_program_texture(asset):legacy_asset_texture(asset)});
                body="MFVector mf_c="+input("vector",coordinate)+";return "+(procedural?"mf_color_program(":"mf_legacy_image(")+parameter+",mf_c.q.xy,"+(text(params,"extension")=="repeat"?"true":"false")+");";
            }
        }
        else if(kind=="color"){result_type="vec4";body="return "+uniform("color")+";";}
        else if(kind=="ramp"){result_type="vec4";auto a=uniform("colorA"),b=uniform("colorB"),contrast=uniform("contrast");body="float mf_f=clamp(("+input("factor","0.5")+"-0.5)*"+contrast+"+0.5,0.0,1.0);return mix("+a+","+b+",mf_f);";}
        else if(kind=="mix"){result_type="vec4";auto f=uniform("factor");body="return mix("+input("colorA","vec4(0.25,0.25,0.25,1.0)")+","+input("colorB","vec4(0.8,0.8,0.8,1.0)")+",clamp("+input("factor",f)+",0.0,1.0));";}
        else if(kind=="math"){result_type="float";auto a=uniform("a"),b=uniform("b"),operation=text(params,"operation");a=input("a",a);b=input("b",b);body="return clamp("+(operation=="maximum"?"max("+a+","+b+")":"("+a+")"+(operation=="add"?"+":operation=="subtract"?"-":"*")+"("+b+")")+",0.0,1.0);";}
        else if(kind=="height"){result_type="float";auto strength=uniform("strength");body="return clamp(0.5+("+input("height","0.5")+"-0.5)*"+strength+",0.0,1.0);";}
        else if(kind=="bump"){result_type="MFVector";auto strength=uniform("strength");body="MFVector mf_v="+input("vector",normal)+";mf_v.h=clamp(0.5+("+input("height","0.5")+"-0.5)*"+strength+",0.0,1.0);mf_v.has_h=1.0;return mf_v;";}
        else if(kind=="principled"){result_type="MFSurface";auto color=uniform("color"),roughness=uniform("roughness"),relief=uniform("relief");body="MFVector mf_v="+input("vector",normal)+";MFSurface mf_s;mf_s.rgba="+input("color",color)+";mf_s.h=mf_v.has_h>0.5?mf_v.h:"+input("height","0.5")+";mf_s.roughness=clamp("+input("roughness",roughness)+",0.08,1.0);mf_s.relief="+relief+";return mf_s;";}
        else if(kind=="output"){result_type="MFSurface";body="return "+input("surface","mf_fallback()")+";";output=name;}
        else throw std::invalid_argument("Unsupported GPU material node");
        functions+=result_type+" "+name+"(vec2 mf_uv){"+body+"}\n";
    }
    if(output.empty())throw std::invalid_argument("Material lacks output");
    program.code=std::string(shader_prelude)+declarations+functions+R"MF(
void fragment() {
    vec4 mf_vertex_color=COLOR;
    MFSurface mf_surface=)MF"+output+R"MF((UV);
    vec2 mf_px=dFdx(UV); vec2 mf_py=dFdy(UV);
    float mf_hx=dFdx(mf_surface.h); float mf_hy=dFdy(mf_surface.h);
    float mf_det=mf_px.x*mf_py.y-mf_px.y*mf_py.x;
    vec2 mf_grad=vec2(0.0);
    if(abs(mf_det)>0.0000000000001) {
        mf_grad=vec2(mf_hx*mf_py.y-mf_hy*mf_px.y,mf_px.x*mf_hy-mf_py.x*mf_hx)/mf_det;
    }
    vec2 mf_slope=mf_grad*mf_surface.relief*0.25;
    float mf_norm=sqrt(dot(mf_slope,mf_slope)+1.0);
    float mf_a=mf_light_degrees*MF_PI/180.0;
    float mf_diffuse=max(0.0,(-mf_slope.x*cos(mf_a)+mf_slope.y*sin(mf_a)+0.66)/mf_norm);
    float mf_shine=pow(max(0.0,(0.4*mf_slope.x-0.45*mf_slope.y+0.8)/mf_norm),4.0+32.0*(1.0-mf_surface.roughness))*(1.0-mf_surface.roughness)*0.25;
    vec3 mf_rgb=clamp(mf_surface.rgba.rgb*(0.38+0.62*mf_diffuse)+vec3(mf_shine),vec3(0.0),vec3(1.0));
    COLOR=vec4(mf_rgb,clamp(mf_surface.rgba.a,0.0,1.0))*mf_vertex_color;
}
)MF";
    return program;
}
}

Ref<ShaderMaterial> procedural_material_shader(const moonflight::Json& graph,double light_degrees){
    try {
        auto program=compile(graph,true);Ref<Shader> shader;
        for(auto& entry:shader_cache)if(entry.code==program.code){entry.used=++cache_clock;shader=entry.shader;break;}
        if(shader.is_null()){
            shader.instantiate();shader->set_code(String::utf8(program.code.c_str()));
            if(shader_cache.size()>=32){auto oldest=std::min_element(shader_cache.begin(),shader_cache.end(),[](const auto& a,const auto& b){return a.used<b.used;});shader_cache.erase(oldest);}
            shader_cache.push_back({program.code,shader,++cache_clock});
        }
        Ref<ShaderMaterial> material;material.instantiate();material->set_shader(shader);
        material->set_shader_parameter("mf_light_degrees",light_degrees);
        for(const auto& parameter:program.parameters)material->set_shader_parameter(StringName(parameter.name.c_str()),parameter.value);
        return material;
    }catch(const std::exception&){return {};}
}
std::string procedural_material_shader_code(const moonflight::Json& graph){return compile(graph,false).code;}
void clear_procedural_material_shader_cache(){shader_cache.clear();asset_cache.clear();cache_clock=0;}
}
