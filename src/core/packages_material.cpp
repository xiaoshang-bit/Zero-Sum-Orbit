#include "packages.hpp"
#include <array>
#include <regex>
#include <set>
#include <stdexcept>

namespace moonflight {
namespace {
void ensure(bool ok,const std::string& msg){if(!ok)throw std::invalid_argument(msg);}
double clamp(double x,double lo=0,double hi=1){return std::clamp(x,lo,hi);}
double fract(double x){return x-std::floor(x);}
double smooth(double x){return x*x*(3-2*x);}
double smoother(double x){return x*x*x*(x*(x*6-15)+10);}
bool among(std::string s,std::initializer_list<const char*> list){for(auto v:list)if(s==v)return true;return false;}
bool hex_color(std::string s){return std::regex_match(s,std::regex("#[a-fA-F0-9]{6}"));}
double hash(int x,int y,int seed=17){uint32_t h=uint32_t(x)*374761393u^uint32_t(y)*668265263u^uint32_t(seed)*1274126177u;h=(h^(h>>13))*1274126177u;return double(h^(h>>16))/4294967295.;}
int positive_mod(int x,int n){return ((x%n)+n)%n;}
double periodic_noise(double x,double y,int seed,int period){period=std::max(1,period);int ix=int(std::floor(x)),iy=int(std::floor(y));double u=smoother(fract(x)),v=smoother(fract(y));auto h=[&](int a,int b){return hash(positive_mod(a,period),positive_mod(b,period),seed);};return (h(ix,iy)*(1-u)+h(ix+1,iy)*u)*(1-v)+(h(ix,iy+1)*(1-u)+h(ix+1,iy+1)*u)*v;}
// Keep the lattice unbounded by a material tile. Conversion through an explicit
// unsigned range also makes distant/negative coordinates well-defined in C++.
uint32_t lattice_index(double cell){double index=std::fmod(cell,4294967296.);if(index<0)index+=4294967296.;return uint32_t(index);}
double lattice_hash(double x,double y,int seed){uint32_t h=lattice_index(x)*374761393u^lattice_index(y)*668265263u^uint32_t(seed)*1274126177u;h=(h^(h>>13))*1274126177u;return double(h^(h>>16))/4294967295.;}
double continuous_noise(double x,double y,int seed){double ix=std::floor(x),iy=std::floor(y),u=smoother(x-ix),v=smoother(y-iy);return (lattice_hash(ix,iy,seed)*(1-u)+lattice_hash(ix+1,iy,seed)*u)*(1-v)+(lattice_hash(ix,iy+1,seed)*(1-u)+lattice_hash(ix+1,iy+1,seed)*u)*v;}
Json rgb(std::string s){ensure(hex_color(s),"Invalid material color");return Json::array({double(std::stoi(s.substr(1,2),nullptr,16))/255,double(std::stoi(s.substr(3,2),nullptr,16))/255,double(std::stoi(s.substr(5,2),nullptr,16))/255});}
Json vector_of(const Json& value,Json fallback=Json::array({0,0,1})){if(value.is_array())return value;if(value.is_object()&&value.contains("vector"))return value["vector"];return fallback;}
std::string expected_socket(std::string input){return input=="surface"?"shader":input=="vector"?"vector":input.rfind("color",0)==0?"color":"value";}
Json defaults(const Json& definitions,std::string type,const Json& values){auto p=definitions.at(type).at("params");for(const auto& v:values.items())p[v.key()]=v.value();return p;}
Json readable_material_node_types(){return material_node_types();}
double texture_value(std::string type,const Json& p,double u,double v){
    if(type=="noise"||type=="voronoi"){
        const double scale=number(p,"scale",1),x=u*scale,y=v*scale;const int seed=int(number(p,"seed",17));
        if(type=="noise"){
            // Rotating each octave avoids aligning all detail to the same square
            // lattice. Scale stays continuous, including values below one.
            double qx=.8*x-.6*y,qy=.6*x+.8*y,a=1,sum=0,total=0;
            for(int o=0;o<int(number(p,"detail",3));++o){sum+=continuous_noise(qx,qy,seed+o)*a;total+=a;a*=.5;double next_x=2*(.8*qx-.6*qy)+17.17;qy=2*(.6*qx+.8*qy)+9.23;qx=next_x;}
            return sum/total;
        }
        double best=4,ix=std::floor(x),iy=std::floor(y);for(int j=-1;j<=1;++j)for(int k=-1;k<=1;++k){double cx=ix+k,cy=iy+j;best=std::min(best,std::hypot(x-cx-lattice_hash(cx,cy,seed),y-cy-lattice_hash(cx,cy,seed+9)));}return clamp(best);
    }
    u=fract(u);v=fract(v);int scale=std::max(1,int(std::round(number(p,"scale",1)))),seed=int(number(p,"seed",17));double x=u*scale,y=v*scale;
    if(type=="wave"){double angle=number(p,"angle")*PI/180;return .5+.5*std::sin((u*std::round(scale*std::cos(angle))+v*std::round(scale*std::sin(angle))+number(p,"distortion")*periodic_noise(x,y,seed,scale))*PI*2);}
    if(type=="brick"){int rows=std::max(2,int(std::round(scale/2.))*2),row=int(std::floor(v*rows));double xx=x+(row%2)*number(p,"offset"),edge=std::min({fract(xx),1-fract(xx),fract(v*rows),1-fract(v*rows)});return edge<number(p,"mortar")?.12:.62+.35*hash(positive_mod(int(std::floor(xx)),scale),row%rows,seed);}
    if(type=="checker"){int n=std::max(2,int(std::round(scale/2.))*2);return (int(std::floor(u*n))+int(std::floor(v*n)))%2==0?.18:.86;}
    if(type=="gradient"){double a=number(p,"angle")*PI/180;return number(p,"radial")!=0?std::hypot(std::sin(PI*(u-.5)),std::sin(PI*(v-.5)))/std::sqrt(2.):.5-.5*std::cos(2*PI*(u*std::round(std::cos(a))+v*std::round(std::sin(a))));}
    throw std::invalid_argument("Unknown texture node");
}
double texture_sample(std::string type,const Json& p,const Json& coordinate,double u,double v){auto c=vector_of(coordinate,Json::array({u,v,0}));if(type=="noise"||type=="voronoi")return texture_value(type,p,c[0],c[1]);if(coordinate.is_object())c=coordinate.value("tileVector",c);double x=c[0],y=c[1];auto du=coordinate.is_object()?coordinate.value("du",Json::array({0,0})):Json::array({0,0}),dv=coordinate.is_object()?coordinate.value("dv",Json::array({0,0})):Json::array({0,0});bool integral=true;for(const auto& q:du){double value=q.get<double>();integral=integral&&std::abs(value-std::round(value))<1e-9;}for(const auto& q:dv){double value=q.get<double>();integral=integral&&std::abs(value-std::round(value))<1e-9;}auto raw=[&](double a,double b){return texture_value(type,p,a,b);};if(integral)return raw(x,y);double sx=smoother(fract(u)),sy=smoother(fract(v)),dx=du[0],dy=du[1],ex=dv[0],ey=dv[1];return (raw(x,y)*(1-sx)+raw(x-dx,y-dy)*sx)*(1-sy)+(raw(x-ex,y-ey)*(1-sx)+raw(x-dx-ex,y-dy-ey)*sx)*sy;}
Json noise_default(){return {{"id","noise-density"},{"name","Flow density"},{"model","density"},{"enabled",true},{"sizeM",.28},{"lengthM",.45},{"flowCycles",1},{"coverage",.55},{"strength",.7},{"softness",.8},{"warp",.8},{"detail",3},{"seed",23}};}
Json color_stops(const Json& p){return Json::array({{{"position",0},{"color",text(p,"colorCore","#eceff5")},{"opacity",1}},{{"position",.25},{"color",text(p,"colorMid","#c1ccdc")},{"opacity",1}},{{"position",.7},{"color",text(p,"colorTip","#78889a")},{"opacity",.65}},{{"position",1},{"color",text(p,"colorTip","#78889a")},{"opacity",0}}});}
Json layer_default(std::string type){Json p={{"id",type=="gas"?"plume-gas":"plume-particles"},{"name",type},{"type",type},{"enabled",type=="gas"},{"lengthM",3},{"widthM",.25},{"curvature",.8},{"spread",4},{"contraction",0},{"opacity",.72},{"edgeSoftness",.8},{"densityFalloff",.3},{"turbulence",.15},{"noiseScale",4},{"flowCycles",1},{"glow",.25},{"gradientMotion",.08},{"gradientCycles",1},{"particleCount",type=="particles"?70:0},{"particleSizeM",.025},{"colorCore","#eceff5"},{"colorMid","#c1ccdc"},{"colorTip","#78889a"},{"noiseLayers",type=="gas"?Json::array({noise_default()}):Json::array()}};p["colorStops"]=color_stops(p);return p;}
void numeric_range(const Json& j,std::string key,double a,double b,bool integer=false){ensure(j.contains(key)&&j[key].is_number(),"Missing numeric parameter: "+key);double v=number(j,key);ensure(std::isfinite(v)&&v>=a&&v<=b&&(!integer||std::floor(v)==v),"Parameter outside range: "+key);}
Json interpolate_color(const Json& layer,double u,double phase){Json stops=layer["colorStops"];double offset=number(layer,"gradientMotion")*std::sin(phase*number(layer,"gradientCycles",1)*2*PI);for(auto& s:stops){double q=number(s,"position");s["position"]=q+offset*q*(1-q);}Json a=stops[0],b=stops.back();if(u<=number(a,"position"))b=a;else if(u>=number(b,"position"))a=b;else for(size_t i=1;i<stops.size();++i)if(u<=number(stops[i],"position")){a=stops[i-1];b=stops[i];break;}double f=a==b?0:(u-number(a,"position"))/(number(b,"position")-number(a,"position"));auto x=rgb(text(a,"color")),y=rgb(text(b,"color"));Json color=Json::array();for(int k=0;k<3;++k)color.push_back(x[k].get<double>()+(y[k].get<double>()-x[k].get<double>())*f);return {{"color",color},{"opacity",number(a,"opacity")+(number(b,"opacity")-number(a,"opacity"))*f}};}
double density_grid(int columns,int seed,double x,double y){x=fract(x/columns)*columns;y=fract(y/32)*32;int ix=int(std::floor(x)),iy=int(std::floor(y));double sx=smooth(fract(x)),sy=smooth(fract(y));auto h=[&](int a,int b){return hash(positive_mod(a,columns),positive_mod(b,32),seed);};return (h(ix,iy)*(1-sx)+h(ix+1,iy)*sx)*(1-sy)+(h(ix,iy+1)*(1-sx)+h(ix+1,iy+1)*sx)*sy;}
double density_sample(const Json& plume,const Json& layer,const Json& n,double x,double y,double phase,double u){int cells=std::clamp(int(std::ceil(number(layer,"lengthM")/number(n,"lengthM"))),2,64),seed=(int(number(plume,"seed"))+int(number(n,"seed")))%100000;double xx=x/number(n,"lengthM")-phase*number(n,"flowCycles")*cells,yy=y/(number(n,"sizeM")*(1+.65*u));auto sample=[&](int octave,double a,double b){return density_grid(cells*(1<<octave),seed+octave*97,a,b);};double wx=(sample(0,xx+13.7,yy+7.3)-.5)*number(n,"warp")*2,wy=(sample(0,xx+21.3,yy-9.1)-.5)*number(n,"warp")*3,sum=0,total=0;for(int i=0;i<int(number(n,"detail"));++i){double f=std::pow(2.,i),w=1/f;sum+=sample(i,(xx+wx)*f,(yy+wy)*f)*w;total+=w;}double coverage=number(n,"coverage"),strength=number(n,"strength");if(coverage==0)return 1;if(coverage==1)return 1-strength;double edge=.005+number(n,"softness")*.32,threshold=1-coverage;return 1-strength*smooth(clamp((sum/total-threshold+edge)/(2*edge)));}
constexpr size_t image_asset_limit=4,image_pixel_budget=262144;
constexpr int image_side_limit=512;
int base64_value(unsigned char c){if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;if(c>='0'&&c<='9')return c-'0'+52;return c=='+'?62:c=='/'?63:-1;}
void validate_base64(const std::string& encoded,size_t bytes){
    const size_t expected=((bytes+2)/3)*4,padding=(3-bytes%3)%3;
    ensure(encoded.size()==expected,"Embedded image has an invalid encoded byte length");
    for(size_t i=0;i<encoded.size();++i)ensure(i<expected-padding?base64_value(static_cast<unsigned char>(encoded[i]))>=0:encoded[i]=='=',"Embedded image must use canonical base64 without paths or whitespace");
    if(padding==1)ensure((base64_value(static_cast<unsigned char>(encoded[encoded.size()-2]))&3)==0,"Embedded image has non-canonical base64 padding");
    if(padding==2)ensure((base64_value(static_cast<unsigned char>(encoded[encoded.size()-3]))&15)==0,"Embedded image has non-canonical base64 padding");
}
struct ColorProgramNode{std::array<int,16> coefficients{};std::array<size_t,4> children{};std::array<double,4> bounds{};double split_x=0,split_y=0;int axis=0;};
std::vector<ColorProgramNode> compile_color_program(const Json& asset){
    ensure(text(asset,"coefficientSpace")=="premultiplied-srgb8","Invalid procedural color coefficient space");
    ensure(asset.contains("nodes")&&asset["nodes"].is_array()&&!asset["nodes"].empty()&&asset["nodes"].size()<=8191,"Procedural color field supports 1–8191 bounded program nodes");
    numeric_range(asset,"tolerance",0,1);numeric_range(asset,"maxError",0,1);numeric_range(asset,"leaves",1,4096,true);ensure(asset.contains("limited")&&asset["limited"].is_boolean(),"Procedural color field must declare approximation limits");
    const auto& nodes=asset["nodes"];std::vector<ColorProgramNode> compiled(nodes.size());std::vector<bool> used(nodes.size());size_t leaves=0;
    std::function<void(size_t,std::array<double,4>,int)> visit=[&](size_t index,std::array<double,4> bounds,int depth){
        ensure(index<nodes.size()&&!used[index]&&depth<=10,"Procedural color field contains a cycle/shared child or exceeds depth 10");used[index]=true;const auto& source=nodes[index];ensure(source.is_object(),"Procedural color node must be an object");auto& target=compiled[index];target.bounds=bounds;
        if(source.contains("coeff")){
            ensure(source.size()==1&&source["coeff"].is_array()&&source["coeff"].size()==16,"Procedural color leaf needs exactly 16 coefficients");
            for(size_t i=0;i<16;++i){const auto& v=source["coeff"][i];ensure(v.is_number_integer()&&v.get<double>()>=-4096&&v.get<double>()<=4096,"Procedural color coefficients exceed their signed bounded range");target.coefficients[i]=v.get<int>();}++leaves;return;
        }
        ensure(source.size()==3&&source.contains("axis")&&source.contains("at")&&source.contains("children"),"Invalid procedural color split node");auto axis=text(source,"axis");target.axis=axis=="x"?1:axis=="y"?2:axis=="xy"?3:0;ensure(target.axis!=0,"Invalid procedural color split axis");
        size_t count=target.axis==3?4:2;ensure(source["children"].is_array()&&source["children"].size()==count,"Procedural color split child count is invalid");
        if(target.axis==3){ensure(source["at"].is_array()&&source["at"].size()==2&&source["at"][0].is_number()&&source["at"][1].is_number(),"Procedural color two-axis split needs two coordinates");target.split_x=source["at"][0].get<double>();target.split_y=source["at"][1].get<double>();}
        else {ensure(source["at"].is_number(),"Procedural color split coordinate must be numeric");if(target.axis==1)target.split_x=source["at"].get<double>();else target.split_y=source["at"].get<double>();}
        if(target.axis&1)ensure(std::isfinite(target.split_x)&&target.split_x>bounds[0]&&target.split_x<bounds[2],"Procedural color X split must stay inside its parent");
        if(target.axis&2)ensure(std::isfinite(target.split_y)&&target.split_y>bounds[1]&&target.split_y<bounds[3],"Procedural color Y split must stay inside its parent");
        for(size_t i=0;i<count;++i){const auto& child=source["children"][i];ensure(child.is_number_integer()&&child.get<double>()>double(index)&&child.get<double>()<double(nodes.size()),"Procedural color children must be forward program indices");target.children[i]=child.get<size_t>();auto region=bounds;if(target.axis==1){if(i==0)region[2]=target.split_x;else region[0]=target.split_x;}else if(target.axis==2){if(i==0)region[3]=target.split_y;else region[1]=target.split_y;}else{bool right=i==1||i==2,bottom=i>=2;if(right)region[0]=target.split_x;else region[2]=target.split_x;if(bottom)region[1]=target.split_y;else region[3]=target.split_y;}visit(target.children[i],region,depth+1);}
    };
    visit(0,{0,0,1,1},0);ensure(std::all_of(used.begin(),used.end(),[](bool present){return present;})&&leaves==size_t(number(asset,"leaves"))&&leaves<=4096,"Procedural color field has unreachable nodes or an invalid leaf budget");return compiled;
}
struct ImageAssetSpec{int width=0,height=0;const std::string* pixels=nullptr;const Json* program=nullptr;};
std::map<std::string,ImageAssetSpec> image_asset_specs(const Json& graph){
    std::map<std::string,ImageAssetSpec> specs;if(!graph.contains("assets"))return specs;
    const auto& assets=graph["assets"];ensure(assets.is_object()&&assets.size()<=image_asset_limit,"Material graph supports at most four embedded images");size_t total=0;
    for(const auto& entry:assets.items()){
        ensure(std::regex_match(entry.key(),std::regex("[a-zA-Z0-9_-]{1,64}")),"Invalid embedded image asset ID");const auto& asset=entry.value();ensure(asset.is_object(),"Embedded image asset must be an object");
        bool procedural=text(asset,"format")=="procedural-color-field-v1";
        for(const auto& field:asset.items())ensure(procedural?among(field.key(),{"width","height","format","colorSpace","name","coefficientSpace","nodes","leaves","tolerance","maxError","limited"}):among(field.key(),{"width","height","format","colorSpace","pixels","name"}),"Unknown embedded image field; external image paths are not supported");
        numeric_range(asset,"width",1,image_side_limit,true);numeric_range(asset,"height",1,image_side_limit,true);
        ensure((procedural||text(asset,"format")=="rgba8-base64")&&text(asset,"colorSpace")=="srgb","Embedded images must contain procedural encoded-sRGB color or legacy RGBA8");
        if(asset.contains("name"))ensure(asset["name"].is_string()&&text(asset,"name").size()<=160,"Embedded image name is too long");
        int width=int(number(asset,"width")),height=int(number(asset,"height"));size_t pixels=size_t(width)*size_t(height);ensure(pixels<=image_pixel_budget-total,"Embedded image pixel budget exceeds 262144 pixels per material graph");total+=pixels;
        if(procedural){compile_color_program(asset);specs.emplace(entry.key(),ImageAssetSpec{width,height,nullptr,&asset});}
        else {ensure(asset.contains("pixels")&&asset["pixels"].is_string(),"Embedded image pixels must be a base64 string");const auto& encoded=asset["pixels"].get_ref<const std::string&>();validate_base64(encoded,pixels*4);specs.emplace(entry.key(),ImageAssetSpec{width,height,&encoded,nullptr});}
    }return specs;
}
struct EmbeddedImage{int width=0,height=0;std::vector<uint8_t> rgba;std::vector<ColorProgramNode> program;};
EmbeddedImage decode_image(const ImageAssetSpec& spec){
    EmbeddedImage image;image.width=spec.width;image.height=spec.height;if(spec.program){image.program=compile_color_program(*spec.program);return image;}image.rgba.resize(size_t(spec.width)*size_t(spec.height)*4);size_t offset=0;const auto& encoded=*spec.pixels;
    for(size_t i=0;i<encoded.size();i+=4){uint32_t bits=uint32_t(base64_value(static_cast<unsigned char>(encoded[i])))<<18|uint32_t(base64_value(static_cast<unsigned char>(encoded[i+1])))<<12;for(size_t j=2;j<4;++j)if(encoded[i+j]!='=')bits|=uint32_t(base64_value(static_cast<unsigned char>(encoded[i+j])))<<(j==2?6:0);for(int shift:{16,8,0})if(offset<image.rgba.size())image.rgba[offset++]=uint8_t((bits>>shift)&255);}
    return image;
}
Json sample_image(const EmbeddedImage& image,double u,double v,bool repeat){
    if(!std::isfinite(u)||!std::isfinite(v)||(!repeat&&(u<0||v<0||u>1||v>1)))return Json::array({0.,0.,0.,0.});
    if(repeat){u=fract(u);v=fract(v);}std::array<double,4> color{};
    if(!image.program.empty()){
        size_t index=0;for(int depth=0;depth<=10;++depth){const auto& node=image.program[index];if(node.axis==0){double x=clamp((u-node.bounds[0])/(node.bounds[2]-node.bounds[0])),y=clamp((v-node.bounds[1])/(node.bounds[3]-node.bounds[1]));for(size_t channel=0;channel<4;++channel)color[channel]=((1-x)*(1-y)*node.coefficients[channel]+x*(1-y)*node.coefficients[4+channel]+x*y*node.coefficients[8+channel]+(1-x)*y*node.coefficients[12+channel])/255;break;}size_t child=node.axis==1?(u<node.split_x?0:1):node.axis==2?(v<node.split_y?0:1):(v<node.split_y?(u<node.split_x?0:1):(u<node.split_x?3:2));index=node.children[child];}
        color[3]=clamp(color[3]);for(size_t channel=0;channel<3;++channel)color[channel]=color[3]>1e-15?clamp(color[channel],0,color[3])/color[3]:0;return color;
    }
    double x=u*image.width-.5,y=v*image.height-.5;int ix=int(std::floor(x)),iy=int(std::floor(y));double fx=x-ix,fy=y-iy;
    for(int j=0;j<2;++j)for(int i=0;i<2;++i){int px=repeat?positive_mod(ix+i,image.width):std::clamp(ix+i,0,image.width-1),py=repeat?positive_mod(iy+j,image.height):std::clamp(iy+j,0,image.height-1);size_t at=(size_t(py)*image.width+size_t(px))*4;double weight=(i?fx:1-fx)*(j?fy:1-fy),alpha=double(image.rgba[at+3])/255;color[3]+=weight*alpha;for(size_t channel=0;channel<3;++channel)color[channel]+=weight*alpha*double(image.rgba[at+channel])/255;}
    // Interpolate premultiplied color to avoid dark/colored fringes at a
    // transparent border, then expose straight RGB plus linear coverage alpha.
    if(color[3]>1e-15)for(size_t channel=0;channel<3;++channel)color[channel]=clamp(color[channel]/color[3]);else color[0]=color[1]=color[2]=0;
    color[3]=clamp(color[3]);return color;
}
}
Json default_material_graph(std::string texture){auto types=material_node_types();if(!types.contains(texture)||types[texture]["output"]!="value")texture="noise";Json nodes=Json::array();auto add=[&](std::string id,std::string type,double x,double y,Json p=Json::object()){nodes.push_back({{"id",id},{"type",type},{"x",x},{"y",y},{"params",defaults(types,type,p)}});};add("n-texture",texture,464,38);add("n-ramp","ramp",684,24,{{"colorA","#525b65"},{"colorB","#bbc3cb"}});add("n-principled","principled",904,60);add("n-output","output",1134,60);add("n-coordinate","coordinate",24,60);add("n-mapping","mapping",244,60);add("n-bump","bump",684,230,{{"strength",1}});Json links=Json::array();auto link=[&](std::string from,std::string to,std::string input){links.push_back({{"from",from},{"to",to},{"input",input}});};link("n-coordinate","n-mapping","vector");link("n-mapping","n-texture","vector");link("n-texture","n-ramp","factor");link("n-ramp","n-principled","color");link("n-texture","n-bump","height");link("n-bump","n-principled","vector");link("n-principled","n-output","surface");return {{"version",2},{"nodes",nodes},{"links",links}};}
Json upgrade_material_graph(Json graph){if(!graph.is_object()||!graph.contains("nodes")||!graph["nodes"].is_array()||!graph.contains("links")||!graph["links"].is_array())return graph;size_t output=graph["nodes"].size();bool principled=false,legacy=false;std::set<std::string> ids;for(size_t i=0;i<graph["nodes"].size();++i){const auto& n=graph["nodes"][i];ids.insert(text(n,"id"));if(text(n,"type")=="output")output=i;if(text(n,"type")=="principled")principled=true;}if(output==graph["nodes"].size())return graph;auto old=graph["nodes"][output];const auto old_params=old.value("params",Json::object());for(const auto& l:graph["links"])if(l["to"]==old["id"]&&text(l,"input")!="surface")legacy=true;legacy=legacy||(graph.value("version",0)!=2&&!principled);for(const auto& v:old_params.items())if(v.key()!="metallic")legacy=true;if(legacy){std::string id="n-principled";for(int i=1;ids.count(id);++i)id="n-principled-"+std::to_string(i);auto params=material_node_types()["principled"]["params"];for(const auto& it:old_params.items())if(it.key()!="metallic")params[it.key()]=it.value();graph["nodes"].push_back({{"id",id},{"type","principled"},{"x",number(old,"x")},{"y",number(old,"y")},{"params",params}});graph["nodes"][output]["x"]=std::min(2000.,number(old,"x")+230);for(auto& l:graph["links"])if(l["to"]==old["id"])l["to"]=id;graph["links"].push_back({{"from",id},{"to",old["id"]},{"input","surface"}});for(auto& n:graph["nodes"])if(text(n,"type")=="bump")n["type"]="height";}graph["nodes"][output]["params"]=Json::object();graph["version"]=2;return graph;}
Json validate_material_graph(const Json& graph){
    const auto image_assets=image_asset_specs(graph);
    ensure(graph.is_object()&&graph.contains("nodes")&&graph["nodes"].is_array()&&graph["nodes"].size()>=1&&graph["nodes"].size()<=64&&graph.contains("links")&&graph["links"].is_array()&&graph["links"].size()<=160,"Material needs 1–64 nodes, at most 160 links");auto types=readable_material_node_types();std::map<std::string,Json> by_id;int outputs=0;
    for(const auto& n:graph["nodes"]){auto id=text(n,"id"),type=text(n,"type");ensure(std::regex_match(id,std::regex("n[a-zA-Z0-9_-]{1,40}"))&&!by_id.count(id)&&types.contains(type),"Invalid node type/ID");by_id[id]=n;numeric_range(n,"x",-2000,2000);numeric_range(n,"y",-2000,2000);if(type=="output")++outputs;auto params=n.value("params",Json::object());ensure(params.is_object(),"Node params must be object");for(const auto& it:params.items()){ensure(types[type]["params"].contains(it.key()),"Unknown node parameter: "+it.key());auto expected=types[type]["params"][it.key()];ensure((expected.is_number()&&it.value().is_number())||(expected.is_string()&&it.value().is_string()),"Node parameter has wrong type");if(it.value().is_number())ensure(std::isfinite(it.value().get<double>())&&std::abs(it.value().get<double>())<=1e6,"Node parameter magnitude exceeded");if(it.key().rfind("color",0)==0)ensure(hex_color(it.value().get<std::string>()),"Invalid node color");}auto p=defaults(types,type,params);if(p.contains("scale"))numeric_range(p,"scale",.1,128);if(type=="mapping"){numeric_range(p,"scaleX",-128,128);numeric_range(p,"scaleY",-128,128);}if(type=="noise")numeric_range(p,"detail",1,5,true);if(type=="math")ensure(among(text(p,"operation"),{"multiply","add","subtract","maximum"}),"Invalid math operation");for(const auto& key:{"roughness","vignette","mortar","offset","factor","strength","relief","distortion","radial"})if(p.contains(key))numeric_range(p,key,0,1);if(p.contains("scaleM"))numeric_range(p,"scaleM",.02,100);}
    for(const auto& n:graph["nodes"])if(text(n,"type")=="image"){auto p=defaults(types,"image",n.value("params",Json::object()));auto id=text(p,"assetId");ensure(id.empty()||image_assets.count(id),"Image node references a missing embedded asset");ensure(among(text(p,"extension"),{"repeat","clip"}),"Image extension must be repeat or clip");}
    ensure(outputs==1,"Material must have exactly one output");std::set<std::string> sockets;for(const auto& l:graph["links"]){auto from=text(l,"from"),to=text(l,"to"),input=text(l,"input");ensure(by_id.count(from)&&by_id.count(to),"Material link references missing node");auto source=types[text(by_id[from],"type")],dest=types[text(by_id[to],"type")];ensure(source["output"].is_string()&&std::find(dest["inputs"].begin(),dest["inputs"].end(),Json(input))!=dest["inputs"].end()&&sockets.insert(to+":"+input).second,"Invalid/duplicate material socket");ensure(source["output"]==expected_socket(input),"Material socket types do not match");}
    std::set<std::string> done,visiting;Json order=Json::array();std::function<void(std::string)> visit=[&](std::string id){if(done.count(id))return;ensure(!visiting.count(id),"Material graph contains a cycle");visiting.insert(id);for(const auto& l:graph["links"])if(text(l,"to")==id)visit(text(l,"from"));visiting.erase(id);done.insert(id);order.push_back(id);};for(const auto& n:graph["nodes"])visit(text(n,"id"));return order;
}
struct MaterialGraphEvaluator::Impl {
    struct Node{std::string type;Json params,color,color_a,color_b;std::map<std::string,size_t> inputs;};
    std::vector<Node> nodes;std::map<std::string,EmbeddedImage> images;
};
MaterialGraphEvaluator::MaterialGraphEvaluator(const Json& graph){
    auto compiled=std::make_shared<Impl>();auto order=validate_material_graph(graph),types=readable_material_node_types();
    std::map<std::string,const Json*> source;for(const auto& node:graph["nodes"])source.emplace(text(node,"id"),&node);std::map<std::string,size_t> indices;
    std::set<std::string> needed,needed_images;std::function<void(const std::string&)> visit=[&](const std::string& id){if(!needed.insert(id).second)return;const auto& node=*source.at(id);if(text(node,"type")=="image"){auto asset=text(node.value("params",Json::object()),"assetId");if(!asset.empty())needed_images.insert(asset);}for(const auto& link:graph["links"])if(text(link,"to")==id)visit(text(link,"from"));};
    for(const auto& node:graph["nodes"])if(text(node,"type")=="output")visit(text(node,"id"));
    if(!needed_images.empty())for(const auto& spec:image_asset_specs(graph))if(needed_images.count(spec.first))compiled->images.emplace(spec.first,decode_image(spec.second));
    // Validation still covers the whole imported graph. Sampling only needs
    // output ancestors, and constant colors need parsing once, not per pixel.
    for(const auto& node_id:order){auto id=node_id.get<std::string>();if(!needed.count(id))continue;const auto& node=*source.at(id);Impl::Node entry;entry.type=text(node,"type");entry.params=defaults(types,entry.type,node.value("params",Json::object()));if(entry.params.contains("color"))entry.color=rgb(text(entry.params,"color"));if(entry.type=="ramp"){entry.color_a=rgb(text(entry.params,"colorA"));entry.color_b=rgb(text(entry.params,"colorB"));}for(const auto& link:graph["links"])if(link["to"]==node_id)entry.inputs.emplace(text(link,"input"),indices.at(text(link,"from")));indices.emplace(id,compiled->nodes.size());compiled->nodes.push_back(std::move(entry));}
    impl_=std::move(compiled);
}
Json MaterialGraphEvaluator::sample(double u,double v,double time) const {
    (void)time;ensure(std::isfinite(u)&&std::isfinite(v),"Invalid material sample coordinate");double image_u=u,image_v=v;std::vector<Json> values;values.reserve(impl_->nodes.size());Json fallback={{"color",Json::array({.12,.12,.12})},{"height",.5},{"roughness",1},{"vignette",0},{"relief",0},{"scaleM",1},{"normal",Json::array({0,0,1})}},result=fallback;
    const Json coordinate={{"vector",Json::array({u,v,0})},{"tileVector",Json::array({fract(u),fract(v),0})},{"imageVector",Json::array({image_u,image_v,0})},{"du",Json::array({1,0})},{"dv",Json::array({0,1})}};
    for(const auto& node:impl_->nodes){const auto& type=node.type;const auto& p=node.params;auto read=[&](const std::string& key,Json otherwise){auto input=node.inputs.find(key);return input==node.inputs.end()?otherwise:values[input->second];};Json value;
        if(among(type,{"noise","wave","brick","checker","voronoi","gradient"}))value=texture_sample(type,p,read("vector",coordinate),u,v);
        else if(type=="coordinate")value=coordinate;
        else if(type=="vector")value=Json::array({p["x"],p["y"],p["z"]});
        else if(type=="mapping"){auto source=read("vector",coordinate),c=vector_of(source,Json::array({u,v,0}));double angle=number(p,"rotationDeg")*PI/180;auto transform=[&](const Json& q){auto at=rotate({q[0].get<double>()*number(p,"scaleX"),q[1].get<double>()*number(p,"scaleY")},angle);return Json::array({at.x,at.y});};auto q=transform(c);value={{"vector",Json::array({q[0].get<double>()+number(p,"locationX"),q[1].get<double>()+number(p,"locationY"),c[2]})},{"du",transform(source.is_object()?source.value("du",Json::array({0,0})):Json::array({0,0}))},{"dv",transform(source.is_object()?source.value("dv",Json::array({0,0})):Json::array({0,0}))}};auto raw=source.is_object()?source.value("imageVector",c):c,iq=transform(raw);value["imageVector"]=Json::array({iq[0].get<double>()+number(p,"locationX"),iq[1].get<double>()+number(p,"locationY"),raw[2]});auto tiled=source.is_object()?source.value("tileVector",c):c,tq=transform(tiled);value["tileVector"]=Json::array({tq[0].get<double>()+number(p,"locationX"),tq[1].get<double>()+number(p,"locationY"),tiled[2]});}
        else if(type=="image"){auto source=read("vector",coordinate),c=source.is_object()?source.value("imageVector",vector_of(source)):vector_of(source);auto image=impl_->images.find(text(p,"assetId"));value=image==impl_->images.end()?Json::array({0.,0.,0.,0.}):sample_image(image->second,c[0].get<double>(),c[1].get<double>(),text(p,"extension")=="repeat");}
        else if(type=="color")value=node.color;
        else if(type=="ramp"){double f=clamp((read("factor",.5).get<double>()-.5)*number(p,"contrast",1)+.5);const auto& a=node.color_a;const auto& b=node.color_b;value=Json::array();for(int k=0;k<3;++k)value.push_back(a[k].get<double>()+(b[k].get<double>()-a[k].get<double>())*f);}
        else if(type=="mix"){auto a=read("colorA",Json::array({.25,.25,.25})),b=read("colorB",Json::array({.8,.8,.8}));double f=clamp(read("factor",p["factor"]).get<double>());value=Json::array();for(int k=0;k<3;++k)value.push_back(a[k].get<double>()+(b[k].get<double>()-a[k].get<double>())*f);if(a.size()>3||b.size()>3){double aa=a.size()>3?a[3].get<double>():1,ab=b.size()>3?b[3].get<double>():1;value.push_back(aa+(ab-aa)*f);}}
        else if(type=="math"){double a=read("a",p["a"]),b=read("b",p["b"]);auto operation=text(p,"operation");value=clamp(operation=="add"?a+b:operation=="subtract"?a-b:operation=="maximum"?std::max(a,b):a*b);}
        else if(type=="height")value=clamp(.5+(read("height",.5).get<double>()-.5)*number(p,"strength"));
        else if(type=="bump"){auto normal=read("vector",Json::array({0,0,1}));value={{"vector",vector_of(normal)},{"height",clamp(.5+(read("height",.5).get<double>()-.5)*number(p,"strength"))}};if(normal.is_object()&&normal.contains("imageVector"))value["imageVector"]=normal["imageVector"];}
        else if(type=="principled"){auto normal=read("vector",Json::array({0,0,1})),color=read("color",node.color);bool alpha=color.is_array()&&color.size()>3;value={{"color",alpha?Json::array({color[0],color[1],color[2]}):color},{"height",normal.is_object()?normal.value("height",read("height",.5)):read("height",.5)},{"normal",vector_of(normal)},{"roughness",clamp(read("roughness",p["roughness"]).get<double>(),.08,1)},{"vignette",clamp(read("vignette",p["vignette"]).get<double>())},{"relief",p["relief"]},{"scaleM",p["scaleM"]}};if(alpha)value["alpha"]=clamp(color[3].get<double>());}
        else if(type=="output"){value=read("surface",fallback);result=value;}
        values.push_back(std::move(value));
    }return result;
}
Json evaluate_material_graph(const Json& graph,double u,double v,double time){return MaterialGraphEvaluator(graph).sample(u,v,time);}
Json default_plume(std::string type,double width){return {{"enabled",type=="engine"||type=="rcs"},{"loopSeconds",2},{"seed",17},{"emitters",Json::array({{{"id","emitter-main"},{"name","Main exhaust"},{"x",-width/2},{"y",0},{"angle",180},{"scale",1}}})},{"layers",Json::array({layer_default("gas"),layer_default("particles")})},{"keyframes",Json::array({{{"phase",0},{"length",1},{"width",1},{"brightness",1}},{{"phase",.5},{"length",1},{"width",1},{"brightness",1}},{{"phase",1},{"length",1},{"width",1},{"brightness",1}}})}};}
Json upgrade_plume(Json p){for(auto& layer:p["layers"]){if(!layer.contains("curvature")){auto shape=text(layer,"shape","cone");ensure(shape=="cone"||shape=="bell","Invalid legacy plume shape");layer["curvature"]=shape=="bell"?number(layer,"bellPower",1.7):1;}layer.erase("shape");layer.erase("bellPower");auto fallback=layer_default(text(layer,"type","gas"));for(const auto& key:{"contraction","gradientMotion","gradientCycles","edgeSoftness","densityFalloff"})if(!layer.contains(key))layer[key]=fallback[key];if(!layer.contains("colorStops"))layer["colorStops"]=color_stops(layer);if(!layer.contains("noiseLayers")){layer["noiseLayers"]=text(layer,"type")=="gas"?Json::array({noise_default()}):Json::array();if(!layer["noiseLayers"].empty())layer["noiseLayers"][0]["strength"]=number(layer,"turbulence",.25);}for(auto& n:layer["noiseLayers"])if(!n.contains("model")){if(n.contains("blockCount"))numeric_range(n,"blockCount",1,96,true);if(!n.contains("coverage"))n["coverage"]=.35+number(n,"blockCount",18)/96*.35;if(!n.contains("warp"))n["warp"]=.75;if(!n.contains("detail"))n["detail"]=3;n["softness"]=std::min(1.,number(n,"softness",.15)+.4);n["model"]="density";n.erase("blockCount");}}return p;}
void validate_plume(const Json& p){
    ensure(p.is_object()&&p.contains("enabled")&&p["enabled"].is_boolean(),"Invalid plume flag");numeric_range(p,"loopSeconds",.2,20);numeric_range(p,"seed",0,99999,true);ensure(p.contains("emitters")&&p["emitters"].is_array()&&p["emitters"].size()<=8&&p.contains("layers")&&p["layers"].is_array()&&p["layers"].size()>=1&&p["layers"].size()<=8&&p.contains("keyframes")&&p["keyframes"].is_array()&&p["keyframes"].size()>=2&&p["keyframes"].size()<=32,"Plume layer/emitter/keyframe limit");std::set<std::string> ids;size_t particles=0;
    for(const auto& e:p["emitters"]){ensure(e.contains("id")&&e["id"].is_string()&&ids.insert(text(e,"id")).second&&e.contains("name")&&e["name"].is_string()&&text(e,"name").size()<=240,"Invalid plume emitter");if(e.contains("mountId"))ensure(std::regex_match(text(e,"mountId"),std::regex("[a-zA-Z0-9_-]{1,80}")),"Invalid emitter mount ID");numeric_range(e,"x",-250,250);numeric_range(e,"y",-250,250);numeric_range(e,"angle",-360,360);numeric_range(e,"scale",.01,10);}ids.clear();
    const std::map<std::string,std::pair<double,double>> ranges={{"lengthM",{.01,100}},{"widthM",{.005,20}},{"spread",{0,100}},{"curvature",{.2,5}},{"contraction",{-4,1}},{"opacity",{0,1}},{"edgeSoftness",{0,1}},{"densityFalloff",{0,2}},{"glow",{0,2}},{"gradientMotion",{0,1}},{"gradientCycles",{1,20}},{"turbulence",{0,1}},{"noiseScale",{1,30}},{"flowCycles",{1,30}},{"particleCount",{0,300}},{"particleSizeM",{.002,2}}};
    for(const auto& l:p["layers"]){auto type=text(l,"type");ensure(among(type,{"gas","particles"})&&l.contains("id")&&l["id"].is_string()&&ids.insert(text(l,"id")).second&&l.contains("name")&&l["name"].is_string()&&text(l,"name").size()<=240&&l.contains("enabled")&&l["enabled"].is_boolean(),"Invalid plume layer");for(const auto& f:ranges)numeric_range(l,f.first,f.second.first,f.second.second,among(f.first,{"noiseScale","flowCycles","particleCount","gradientCycles"}));for(const auto& c:{"colorCore","colorMid","colorTip"})ensure(hex_color(text(l,c)),"Invalid plume color");ensure(l.contains("colorStops")&&l["colorStops"].is_array()&&l["colorStops"].size()>=2&&l["colorStops"].size()<=16,"Expected 2–16 gradient stops");double previous=-1;for(const auto& s:l["colorStops"]){numeric_range(s,"position",0,1);numeric_range(s,"opacity",0,1);ensure(number(s,"position")>previous&&hex_color(text(s,"color")),"Gradient stops must increase");previous=number(s,"position");}ensure(l.contains("noiseLayers")&&l["noiseLayers"].is_array()&&l["noiseLayers"].size()<=4&&(type!="particles"||l["noiseLayers"].empty()),"At most four density layers on gas only");std::set<std::string> noises;for(const auto& n:l["noiseLayers"]){ensure(text(n,"model")=="density"&&n.contains("id")&&n["id"].is_string()&&noises.insert(text(n,"id")).second&&n.contains("name")&&n["name"].is_string()&&text(n,"name").size()<=240&&n.contains("enabled")&&n["enabled"].is_boolean(),"Invalid density noise");numeric_range(n,"sizeM",.005,50);numeric_range(n,"lengthM",.005,100);numeric_range(n,"flowCycles",0,30,true);for(const auto& key:{"coverage","strength","softness"})numeric_range(n,key,0,1);numeric_range(n,"warp",0,2);numeric_range(n,"detail",1,4,true);numeric_range(n,"seed",0,99999,true);}if(type=="particles"&&flag(l,"enabled"))particles+=size_t(number(l,"particleCount"));}
    ensure(p["emitters"].size()*particles<=2000,"At most 2000 simultaneous plume particles");double previous=-1;for(const auto& k:p["keyframes"]){numeric_range(k,"phase",0,1);ensure(number(k,"phase")>previous,"Keyframe phase must increase");previous=number(k,"phase");for(const auto& key:{"length","width","brightness"})numeric_range(k,key,0,3);}ensure(number(p["keyframes"][0],"phase")==0&&number(p["keyframes"].back(),"phase")==1,"Loop needs endpoints at zero and one");for(const auto& key:{"length","width","brightness"})ensure(p["keyframes"][0][key]==p["keyframes"].back()[key],"Loop endpoints must match");
}
namespace {
Json plume_envelope_unchecked(const Json& p,double time){
    // Remainder before division also stays finite for very large saved times.
    double phase=std::fmod(time,number(p,"loopSeconds"))/number(p,"loopSeconds");
    if(phase<0)phase+=1;
    const auto& keys=p["keyframes"];const Json* a=&keys[0];const Json* b=&keys.back();
    for(size_t i=1;i<keys.size();++i)if(phase<=number(keys[i],"phase")){a=&keys[i-1];b=&keys[i];break;}
    double blend=smooth(clamp((phase-number(*a,"phase"))/(number(*b,"phase")-number(*a,"phase"))));
    Json env={{"phase",phase}};
    for(const auto& key:{"length","width","brightness"})env[key]=number(*a,key)+(number(*b,key)-number(*a,key))*blend;
    return env;
}
struct PlumeVertex {Vec2d point;std::array<double,4> color;};
struct PlumeCell {std::array<PlumeVertex,4> vertices;};
struct PlumeParticle {Vec2d point;std::array<double,3> color;double radius=0,alpha=0,glow_radius=0,glow_alpha=0;};
struct PlumeLayerFrame {const Json* source=nullptr;int longitudinal=0;std::vector<PlumeCell> cells;std::vector<PlumeParticle> particles;};
constexpr size_t plume_gas_quad_budget=8192;
constexpr size_t plume_particle_budget=2000;
constexpr int plume_cross_sections=16;
}
Json plume_envelope(const Json& p,double time){
    validate_plume(p);ensure(std::isfinite(time),"Invalid plume time");return plume_envelope_unchecked(p,time);
}
Json plume_color(const Json& layer,double position,double phase){
    ensure(std::isfinite(position)&&std::isfinite(phase),"Invalid plume color sample");
    ensure(layer.contains("colorStops")&&layer["colorStops"].is_array()&&layer["colorStops"].size()>=2&&layer["colorStops"].size()<=16,"Expected 2–16 gradient stops");
    double previous=-1;for(const auto& stop:layer["colorStops"]){numeric_range(stop,"position",0,1);numeric_range(stop,"opacity",0,1);ensure(number(stop,"position")>previous&&hex_color(text(stop,"color")),"Gradient stops must increase");previous=number(stop,"position");}
    numeric_range(layer,"gradientMotion",0,1);numeric_range(layer,"gradientCycles",1,20,true);
    return interpolate_color(layer,clamp(position),fract(phase));
}
Json plume_frame(const Json& p,double time,int samples){
    validate_plume(p);ensure(std::isfinite(time),"Invalid plume time");
    auto env=plume_envelope_unchecked(p,time);double phase=number(env,"phase");
    Json frame={{"phase",phase},{"envelope",env},{"emitters",Json::array()},{"gasQuads",0},{"gasQuadBudget",plume_gas_quad_budget},{"particleCount",0},{"particleBudget",plume_particle_budget}};
    if(!flag(p,"enabled")||p["emitters"].empty())return frame;
    size_t gas_layers=0;for(const auto& l:p["layers"])if(flag(l,"enabled")&&text(l,"type")=="gas")++gas_layers;
    // Allocate one budget over every layer AND every nozzle. A maximal valid
    // 8-layer/8-nozzle project still emits at most 8192 quads, never 64 copies
    // of an independently unbounded density mesh.
    samples=std::clamp(samples,8,128);
    if(gas_layers)samples=std::min(samples,int(plume_gas_quad_budget/(gas_layers*p["emitters"].size()*plume_cross_sections)));
    const std::array<double,17> soft_cross={-1,-.95,-.875,-.75,-.625,-.5,-.375,-.25,0,.25,.375,.5,.625,.75,.875,.95,1};
    const std::array<double,17> halo_cross={-1.35,-1.2,-1.0001,-1,-.85,-.65,-.45,-.25,0,.25,.45,.65,.85,1,1.0001,1.2,1.35};
    std::vector<PlumeLayerFrame> local_layers;local_layers.reserve(p["layers"].size());
    size_t layer_index=0;
    for(const auto& l:p["layers"]){
        size_t index=layer_index++;if(!flag(l,"enabled"))continue;
        double length=number(l,"lengthM")*number(env,"length"),width=number(l,"widthM")*number(env,"width");
        PlumeLayerFrame output;output.source=&l;output.longitudinal=samples;
        if(length<1e-6||width<1e-6||number(env,"brightness")<=0){local_layers.push_back(std::move(output));continue;}
        double seed=number(p,"seed"),turbulence=number(l,"turbulence"),flow=number(l,"flowCycles"),noise_scale=number(l,"noiseScale"),glow=number(l,"glow");
        auto center=[&](double u){double a=hash(13,7,int(seed))*2*PI;return width*turbulence*u*(.65*std::sin(u*noise_scale*2*PI-phase*2*PI*flow+a)+.35*std::sin(u*noise_scale*1.4*PI+phase*2*PI*(flow+1)+a));};
        auto half=[&](double u){return width*.5*(1+number(l,"spread")*std::pow(u,number(l,"curvature")))*(1-number(l,"contraction")*u);};
        if(text(l,"type")=="gas"){
            const auto& cross=glow>0?halo_cross:soft_cross;
            std::vector<PlumeVertex> vertices(size_t(samples+1)*cross.size());
            for(int i=0;i<=samples;++i){
                double u=double(i)/samples,h=half(u),c=center(u);auto col=interpolate_color(l,u,phase);
                double dilution=std::pow(width*.5/std::max(h,width*.5),number(l,"densityFalloff"));
                const auto& rgb=col["color"];double base=number(l,"opacity")*number(env,"brightness")*number(col,"opacity")*dilution;
                for(size_t j=0;j<cross.size();++j){
                    double v=std::abs(cross[j]),local_y=cross[j]*h,softness=number(l,"edgeSoftness");
                    double radial=softness==0?(v<=1?1.:0.):smooth(clamp((1-v)/softness));
                    double halo=glow>0?glow*.13*std::exp(-v*v*2.6)*smooth(clamp((1.35-v)/.16)):0;
                    double density=1;
                    if(radial+halo>1e-8)for(const auto& noise:l["noiseLayers"])if(flag(noise,"enabled")&&number(noise,"strength")>0)density*=density_sample(p,l,noise,u*length,local_y,phase,u);
                    vertices[size_t(i)*cross.size()+j]={{u*length,c+local_y},{rgb[0].get<double>(),rgb[1].get<double>(),rgb[2].get<double>(),clamp(base*(radial+halo)*density)}};
                }
            }
            output.cells.reserve(size_t(samples)*plume_cross_sections);
            for(int i=0;i<samples;++i)for(int j=0;j<plume_cross_sections;++j){
                PlumeCell cell{{vertices[size_t(i)*cross.size()+j],vertices[size_t(i+1)*cross.size()+j],vertices[size_t(i+1)*cross.size()+j+1],vertices[size_t(i)*cross.size()+j+1]}};
                double maximum=0;for(const auto& vertex:cell.vertices)maximum=std::max(maximum,vertex.color[3]);
                if(maximum>1e-7)output.cells.push_back(std::move(cell));
            }
        }else{
            int count=int(number(l,"particleCount"));output.particles.reserve(size_t(count));
            for(int i=0;i<count;++i){
                double u=fract(phase*flow+hash(i,int(index),int(seed))),side=hash(i,7+int(index),int(seed))*2-1;
                double y=side*half(u)*.85+std::sin(u*noise_scale+phase*2*PI*flow+i)*turbulence*width*.3;
                auto col=interpolate_color(l,u,phase);const auto& rgb=col["color"];double fade=std::pow(std::sin(PI*u),2);
                double base=number(l,"opacity")*number(env,"brightness")*number(col,"opacity")*fade;
                double radius=number(l,"particleSizeM")*(.6+.7*hash(i,int(index)+13,int(seed)));
                output.particles.push_back({{u*length,y},{rgb[0].get<double>(),rgb[1].get<double>(),rgb[2].get<double>()},radius,clamp(base),radius*(2+glow),std::min(.5,base*glow*.2)});
            }
        }
        local_layers.push_back(std::move(output));
    }
    size_t gas_count=0,particle_count=0;
    for(const auto& e:p["emitters"]){
        double angle=number(e,"angle")*PI/180,scale=number(e,"scale");auto world=[&](Vec2d q){auto at=rotate(q*scale,angle)+Vec2d{number(e,"x"),number(e,"y")};return Json{{"x",at.x},{"y",at.y}};};
        Json emitter={{"id",e["id"]},{"layers",Json::array()}};
        for(const auto& local:local_layers){
            const auto& l=*local.source;Json layer={{"id",l["id"]},{"type",l["type"]},{"glow",l["glow"]},{"strips",Json::array()},{"particles",Json::array()},{"longitudinalSamples",local.longitudinal},{"transverseSamples",text(l,"type")=="gas"?plume_cross_sections:0}};
            for(const auto& cell:local.cells){
                ensure(gas_count<plume_gas_quad_budget,"Plume frame geometry budget exceeded");++gas_count;
                Json points=Json::array(),colors=Json::array();std::array<double,4> average{};
                for(const auto& vertex:cell.vertices){points.push_back(world(vertex.point));colors.push_back(vertex.color);for(size_t channel=0;channel<4;++channel)average[channel]+=vertex.color[channel]*.25;}
                layer["strips"].push_back({{"points",std::move(points)},{"colors",std::move(colors)},{"color",Json::array({average[0],average[1],average[2]})},{"alpha",average[3]},{"edgeSoftness",l["edgeSoftness"]}});
            }
            for(const auto& particle:local.particles){
                ensure(particle_count<plume_particle_budget,"Plume frame particle budget exceeded");++particle_count;
                layer["particles"].push_back({{"position",world(particle.point)},{"radius",particle.radius*scale},{"color",particle.color},{"alpha",particle.alpha},{"glowRadius",particle.glow_radius*scale},{"glowAlpha",particle.glow_alpha}});
            }
            emitter["layers"].push_back(std::move(layer));
        }
        frame["emitters"].push_back(std::move(emitter));
    }
    frame["gasQuads"]=gas_count;frame["particleCount"]=particle_count;
    return frame;
}
Json default_shortcuts(){return {{"save","Ctrl+KeyS"},{"undo","Ctrl+KeyZ"},{"redo","Ctrl+KeyY"},{"duplicate","Ctrl+KeyD"},{"group","Ctrl+KeyG"},{"ungroup","Ctrl+Shift+KeyG"},{"select","KeyV"},{"rectangle","KeyR"},{"ellipse","KeyE"},{"line","KeyL"},{"polygon","KeyP"},{"vertex","KeyG"},{"mount","KeyM"},{"pivot","KeyO"},{"fit","KeyF"},{"remove","Delete"},{"play","Space"},{"export","Ctrl+Shift+KeyE"}};}
void validate_shortcuts(const Json& map){ensure(map.is_object(),"Shortcuts must be an object");std::set<std::string> used;const std::regex pattern("((Ctrl|Alt|Shift)\\+)*(Key[A-Z]|Digit[0-9]|Space|Delete|Backspace|Arrow(Left|Right|Up|Down)|F([1-9]|1[0-2]))");const auto defaults=default_shortcuts();for(const auto& item:defaults.items()){auto key=text(map,item.key());ensure(std::regex_match(key,pattern)&&used.insert(key).second,"Invalid or duplicate shortcut: "+item.key());}}
std::string shortcut_key(std::string code,bool ctrl,bool alt,bool shift){return std::string(ctrl?"Ctrl+":"")+(alt?"Alt+":"")+(shift?"Shift+":"")+code;}
}
