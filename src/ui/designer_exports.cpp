#include "ui/designer_exports.hpp"
#include "godot/app.hpp"
#include "core/packages.hpp"
#include "ui/material_graph_cache.hpp"
#include "ui/designer_material_scope.hpp"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <array>
#include <map>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
struct Raster {
    Ref<Image> image;
    double x=0,y=0,scale=1;
    int left=0,top=0,width=512,height=512;
    size_t budget=40000000;
    Raster(int w,int h){image=Image::create(w,h,false,Image::FORMAT_RGBA8);image->fill(Color(0,0,0,0));width=w;height=h;}
    void consume(size_t work){if(work>budget)throw std::runtime_error("导出超过绘制预算，请减少重复图层、顶点或粒子大小");budget-=work;}
    Vector2 pixel(Vec2d p) const{return {float(left+(p.x-x)*scale),float(top+(p.y-y)*scale)};}
    void blend(int px,int py,Color color){if(px<left||py<top||px>=left+width||py>=top+height||color.a<=0)return;auto old=image->get_pixel(px,py);float alpha=color.a+old.a*(1-color.a);if(alpha<=0)return;image->set_pixel(px,py,Color((color.r*color.a+old.r*old.a*(1-color.a))/alpha,(color.g*color.a+old.g*old.a*(1-color.a))/alpha,(color.b*color.a+old.b*old.a*(1-color.a))/alpha,alpha));}
    template<class Shade> void fill(const Json& rings,Shade shade){
        std::vector<std::vector<Vector2>> polygons;double low=top+height,high=top;size_t vertices=0;
        for(const auto& ring:rings){std::vector<Vector2> points;for(const auto& p:ring){auto at=pixel({number(p,"x"),number(p,"y")});points.push_back(at);low=std::min(low,double(at.y));high=std::max(high,double(at.y));}vertices+=points.size();polygons.push_back(std::move(points));}
        int begin=std::max(top,int(std::floor(low))),end=std::min(top+height,int(std::ceil(high)));size_t work=size_t(std::max(0,end-begin))*vertices;if(work>budget)throw std::runtime_error("导出几何超过扫描预算，请减少重复图层或顶点");budget-=work;
        for(int py=begin;py<end;++py){std::vector<double> xs;for(const auto& ring:polygons)for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()];double yy=py+.5;if((a.y<=yy&&b.y>yy)||(b.y<=yy&&a.y>yy))xs.push_back(a.x+(yy-a.y)*(b.x-a.x)/(b.y-a.y));}std::sort(xs.begin(),xs.end());for(size_t i=0;i+1<xs.size();i+=2){int l=std::max(left,int(std::ceil(xs[i]-.5))),r=std::min(left+width,int(std::ceil(xs[i+1]-.5)));consume(size_t(std::max(0,r-l)));for(int px=l;px<r;++px)blend(px,py,shade(x+(px+.5-left)/scale,y+(py+.5-top)/scale));}}
    }
    void stroke(const Json& points,Color c,double thickness,bool closed){if(points.size()<2)return;size_t count=closed?points.size():points.size()-1;for(size_t i=0;i<count;++i){auto a=pixel({number(points[i],"x"),number(points[i],"y")}),b=pixel({number(points[(i+1)%points.size()],"x"),number(points[(i+1)%points.size()],"y")});auto d=b-a;float radius=float(std::max(.5,thickness*scale/2));int lo_x=std::max(left,int(std::floor(std::min(a.x,b.x)-radius))),hi_x=std::min(left+width,int(std::ceil(std::max(a.x,b.x)+radius))),lo_y=std::max(top,int(std::floor(std::min(a.y,b.y)-radius))),hi_y=std::min(top+height,int(std::ceil(std::max(a.y,b.y)+radius)));size_t work=size_t(std::max(0,hi_x-lo_x))*std::max(0,hi_y-lo_y);if(work>budget)throw std::runtime_error("导出描边超过扫描预算");budget-=work;for(int py=lo_y;py<hi_y;++py)for(int px=lo_x;px<hi_x;++px){Vector2 p{float(px+.5),float(py+.5)};float t=d.length_squared()>0?std::clamp((p-a).dot(d)/d.length_squared(),0.f,1.f):0;if(p.distance_to(a+d*t)<=radius)blend(px,py,c);}}}
};
Json line_points(const Json& shape){
    auto source=shape["points"];if(source.empty())source=Json::array({{{"x",-.5},{"y",0}},{{"x",.5},{"y",0}}});Json points=Json::array();
    for(const auto& p:source){auto q=rotate({number(p,"x")*number(shape,"w"),number(p,"y")*number(shape,"h")},number(shape,"rotation")*PI/180)+Vec2d{number(shape,"x"),number(shape,"y")};points.push_back({{"x",q.x},{"y",q.y}});}return points;
}
void bounds_rectangle(Json& rings,double x,double y,double width,double height){rings.push_back(Json::array({{{"x",x},{"y",y}},{{"x",x+width},{"y",y}},{{"x",x+width},{"y",y+height}},{{"x",x},{"y",y+height}}}));}
Json visible_rings(const Json& project){
    Json rings=Json::array();
    for(const auto& shape:project["shapes"]){
        if(!flag(shape,"visible"))continue;auto contours=shape_rings(shape);
        if(text(shape,"kind")=="line"){if(!flag(shape,"strokeEnabled"))continue;contours.push_back(line_points(shape));}
        for(const auto& ring:contours){rings.push_back(ring);if(flag(shape,"strokeEnabled")&&number(shape,"strokeWidth")>0){auto b=rings_bounds(Json::array({ring}));double radius=number(shape,"strokeWidth")/2;bounds_rectangle(rings,number(b,"x")-radius,number(b,"y")-radius,number(b,"width")+2*radius,number(b,"height")+2*radius);}}
    }
    return rings;
}
void fit(Raster& raster,const Json& rings,const Json& properties,double padding=.08){auto b=rings_bounds(rings);double width=std::max(.02,number(b,"width")),height=std::max(.02,number(b,"height"));if(rings.empty()){width=number(properties,"width",1);height=number(properties,"height",1);b={{"x",-width/2},{"y",-height/2},{"width",width},{"height",height}};}raster.scale=std::min(raster.width*(1-2*padding)/width,raster.height*(1-2*padding)/height);raster.x=number(b,"x")+width/2-raster.width/raster.scale/2;raster.y=number(b,"y")+height/2-raster.height/raster.scale/2;}
struct ExportTile {int side=32;std::vector<Color> colors;double scale=1,vignette=0,roughness=.5;};
struct ExportTileCacheEntry{Json graph;double light=0;uint64_t used=0;ExportTile tile;};
std::map<std::string,ExportTileCacheEntry> export_tiles;
uint64_t export_tile_serial=0;
const ExportTile& export_tile(const Json& graph,double light_degrees){
    for(auto& entry:export_tiles){auto& cached=entry.second;if(cached.light==light_degrees&&same_material_graph_appearance(cached.graph,graph)){cached.used=++export_tile_serial;return cached.tile;}}
    bool image_color=false;for(const auto& node:graph["nodes"])image_color=image_color||text(node,"type")=="image";ExportTile tile;tile.side=image_color?512:graph["nodes"].size()<=16?32:16;int side=tile.side;
    MaterialGraphEvaluator evaluator(graph);struct Sample{Color color;double height=0,relief=0,roughness=.5;};std::vector<Sample> samples(size_t(side*side));for(int y=0;y<side;++y)for(int x=0;x<side;++x){auto value=evaluator.sample((x+.5)/side,(y+.5)/side);const auto& rgb=value["color"];samples[size_t(y*side+x)]={Color(float(rgb[0].get<double>()),float(rgb[1].get<double>()),float(rgb[2].get<double>()),float(number(value,"alpha",1))),number(value,"height"),number(value,"relief",.2),number(value,"roughness",.5)};}
    auto sample=[&](int x,int y)->const Sample&{return samples[size_t(((y+side)%side)*side+(x+side)%side)];};tile.colors.resize(size_t(side*side));
    for(int y=0;y<side;++y)for(int x=0;x<side;++x){const auto& value=sample(x,y);double dx=(sample(x+1,y).height-sample(x-1,y).height)*value.relief*4,dy=(sample(x,y+1).height-sample(x,y-1).height)*value.relief*4,n=std::sqrt(dx*dx+dy*dy+1),light=std::max(0.,(-dx*std::cos(light_degrees*PI/180)+dy*std::sin(light_degrees*PI/180)+.66)/n),rough=value.roughness,shine=std::pow(std::max(0.,(.4*dx-.45*dy+.8)/n),4+32*(1-rough))*(1-rough)*.25;const auto& c=value.color;tile.colors[size_t(y*side+x)]=Color(float(std::clamp(double(c.r)*(.38+.62*light)+shine,0.,1.)),float(std::clamp(double(c.g)*(.38+.62*light)+shine,0.,1.)),float(std::clamp(double(c.b)*(.38+.62*light)+shine,0.,1.)),c.a);}
    auto surface=evaluator.sample(.5,.5);tile.scale=number(surface,"scaleM",1);tile.vignette=number(surface,"vignette");tile.roughness=image_color?1:number(surface,"roughness",.5);
    if(export_tiles.size()>=8){auto oldest=export_tiles.begin();for(auto it=export_tiles.begin();it!=export_tiles.end();++it)if(it->second.used<oldest->second.used)oldest=it;export_tiles.erase(oldest);}auto key="material-export-"+std::to_string(++export_tile_serial);return export_tiles.emplace(key,ExportTileCacheEntry{graph,light_degrees,export_tile_serial,std::move(tile)}).first->second.tile;
}
void part(Raster& raster,const Json& project,double light_degrees){
    for(const auto& shape:project["shapes"]){if(!flag(shape,"visible"))continue;auto rings=shape_rings(shape);auto fill=Color::html(String::utf8(text(shape,"fill").c_str()));fill.a=float(number(shape,"opacity",1));const ExportTile* tile=nullptr;for(const auto& material:project["materials"])if(material["id"]==shape["materialId"]){tile=&export_tile(material["graph"],light_degrees);break;}
        Json surface_rings=rings;auto group=text(shape,"groupId");if(!group.empty()){surface_rings=Json::array();for(const auto& sibling:project["shapes"])if(text(sibling,"groupId")==group&&flag(sibling,"visible")&&text(sibling,"kind")!="line")for(const auto& ring:shape_rings(sibling))surface_rings.push_back(ring);}auto box=rings_bounds(surface_rings);double width=number(box,"width"),height=number(box,"height"),cx=number(box,"x")+width/2,cy=number(box,"y")+height/2,radius=std::max(width,height)*.7,lx=std::cos(light_degrees*PI/180),ly=std::sin(light_degrees*PI/180),extent=std::max(.0001,std::abs(lx)*width/2+std::abs(ly)*height/2);
        if(text(shape,"kind")!="line")raster.fill(rings,[&](double x,double y){if(!tile)return fill;int tx=int(std::floor((x-cx)/tile->scale*tile->side))%tile->side,ty=int(std::floor((y-cy)/tile->scale*tile->side))%tile->side;auto c=tile->colors[size_t(((ty+tile->side)%tile->side)*tile->side+(tx+tile->side)%tile->side)];double edge=std::clamp((std::hypot(x-cx,y-cy)/std::max(.0001,radius)-.15)/.85,0.,1.);float shade=float(1-tile->vignette*edge),alpha=c.a*fill.a;c.r*=shade;c.g*=shade;c.b*=shade;double along=.5+((x-cx)*lx+(y-cy)*ly)/(2*extent),spread=.045+.16*tile->roughness,highlight=(1-tile->roughness)*(1-tile->roughness)*.8*std::max(0.,1-std::abs(along-.74)/spread);c=c.lerp(Color(1,1,1),float(highlight));c.a=alpha;return c;});
        auto stroke=Color::html(String::utf8(text(shape,"stroke").c_str()));stroke.a=fill.a;if(flag(shape,"strokeEnabled")){if(text(shape,"kind")=="line")raster.stroke(line_points(shape),stroke,number(shape,"strokeWidth"),false);else for(const auto& ring:rings)raster.stroke(ring,stroke,number(shape,"strokeWidth"),true);}
    }
}

void write_text(const String& path,const std::string& value){auto f=FileAccess::open(path,FileAccess::WRITE);if(f.is_null())throw std::runtime_error("无法写入导出文件");f->store_string(String::utf8(value.c_str()));f->flush();}
std::string meta_text(MoonFlightApp* app,const char* key){return String(app->get_meta(key,String())).utf8().get_data();}
bool import_image_material(MoonFlightApp* app,const String& path){
    if(!app||!app->designer||app->page!="designer")throw std::runtime_error("请先回到开发者工具");
    const auto binding=designer_material_binding_scope(app),target=meta_text(app,"designer_image_material"),node_id=meta_text(app,"designer_image_node");
    if(binding!=meta_text(app,"designer_image_binding")||target!=meta_text(app,"designer_material")||text(app->designer->project["metadata"],"id")!=meta_text(app,"designer_image_project"))throw std::runtime_error("导入对象已变化，请在当前材质重新载入图片");
    auto error=designer_material_edit_error(app);if(!error.empty())throw std::runtime_error(error);
    Json graph;for(const auto& material:app->designer->project["materials"])if(text(material,"id")==target)graph=material["graph"];if(graph.is_null())throw std::runtime_error("目标材质已经不存在");
    if(!node_id.empty()){bool found=false;for(const auto& node:graph["nodes"])found=found||(text(node,"id")==node_id&&text(node,"type")=="image");if(!found)throw std::runtime_error("图像节点已经不存在，请重新添加");}
    else if(graph["nodes"].size()>=64)throw std::runtime_error("节点总数不能超过 64，请先删除不用的节点");
    auto source=FileAccess::open(path,FileAccess::READ);if(source.is_null()||source->get_length()>32*1024*1024)throw std::runtime_error("无法读取图片，或图片文件超过 32 MiB");source.unref();
    Ref<Image> image;image.instantiate();if(image->load(path)!=OK||image->is_empty())throw std::runtime_error("无法解码图片，请使用 PNG、JPG、WebP 或 BMP");
    int original_w=image->get_width(),original_h=image->get_height();double ratio=std::min(1.,256./std::max(original_w,original_h));if(ratio<1)image->resize(std::max(1,int(std::lround(original_w*ratio))),std::max(1,int(std::lround(original_h*ratio))),Image::INTERPOLATE_LANCZOS);image->convert(Image::FORMAT_RGBA8);
    auto bytes=image->get_data();std::vector<uint8_t> rgba(bytes.ptr(),bytes.ptr()+bytes.size());auto program=image_to_procedural_color(image->get_width(),image->get_height(),rgba);program["name"]=std::string(path.get_file().substr(0,40).utf8().get_data());
    std::string selected=node_id;int serial=int(app->get_meta("designer_serial",0));if(selected.empty()){for(;;){selected="n-image-"+std::to_string(++serial);bool exists=false;for(const auto& node:graph["nodes"])exists=exists||text(node,"id")==selected;if(!exists)break;}graph["nodes"].push_back({{"id",selected},{"type","image"},{"x",360},{"y",280},{"params",material_node_types()["image"]["params"]}});}
    std::string asset_id;do{asset_id="image-color-"+std::to_string(++serial);}while(graph.contains("assets")&&graph["assets"].contains(asset_id));
    for(auto& node:graph["nodes"])if(text(node,"id")==selected)node["params"]["assetId"]=asset_id;
    Json assets=Json::object();std::set<std::string> referenced;for(const auto& node:graph["nodes"])if(text(node,"type")=="image")referenced.insert(text(node.value("params",Json::object()),"assetId"));if(graph.contains("assets"))for(const auto& asset:graph["assets"].items())if(referenced.count(asset.key()))assets[asset.key()]=asset.value();assets[asset_id]=program;graph["assets"]=std::move(assets);
    // The direct import entry applies its new color to the existing surface;
    // replacing a node's source preserves all of that node's connections.
    if(node_id.empty()){
        std::string surface,mapping;for(const auto& node:graph["nodes"]){if(surface.empty()&&text(node,"type")=="principled")surface=text(node,"id");if(mapping.empty()&&text(node,"type")=="mapping")mapping=text(node,"id");}
        if(!surface.empty()){Json links=Json::array();for(const auto& link:graph["links"])if(text(link,"to")!=surface||text(link,"input")!="color")links.push_back(link);links.push_back({{"from",selected},{"to",surface},{"input","color"}});if(!mapping.empty())links.push_back({{"from",mapping},{"to",selected},{"input","vector"}});graph["links"]=std::move(links);}
    }
    designer_material_execute(app,"set_graph",{{"graph",graph}});app->set_meta("designer_serial",serial);app->set_meta("designer_node",String::utf8(selected.c_str()));app->set_meta("designer_pending_draft",true);app->show_message(String::utf8("图片已自动简化为程序材质：")+path.get_file()+String::utf8(" · 可撤销"));app->call_deferred("rebuild");return true;
}
}
void designer_begin_image_import(MoonFlightApp* app,bool create_node){
    auto error=designer_material_edit_error(app);if(!error.empty())throw std::runtime_error(error);
    const auto target=meta_text(app,"designer_material"),selected=create_node?std::string():meta_text(app,"designer_node");if(!create_node){bool found=false;for(const auto& material:app->designer->project["materials"])if(text(material,"id")==target)for(const auto& node:material["graph"]["nodes"])found=found||(text(node,"id")==selected&&text(node,"type")=="image");if(!found)throw std::runtime_error("请先选择图像材质节点");}
    for(const auto& entry:std::map<const char*,std::string>{{"designer_image_material",target},{"designer_image_node",selected},{"designer_image_binding",designer_material_binding_scope(app)},{"designer_image_project",text(app->designer->project["metadata"],"id")}})app->set_meta(entry.first,String::utf8(entry.second.c_str()));
    app->file_action="load_dev_image";app->file_dialog->clear_filters();app->file_dialog->add_filter("*.png,*.jpg,*.jpeg,*.webp,*.bmp","PNG / JPG / WebP / BMP");app->file_dialog->set_file_mode(FileDialog::FILE_MODE_OPEN_FILE);app->file_dialog->set_current_file(String());app->file_dialog->popup_centered_ratio(.75f);
}
bool designer_export_asset(MoonFlightApp* app,const String& action,const String& path){
    if(action=="load_dev_image")return import_image_material(app,path);
    if(action!="save_dev_svg"&&action!="save_dev_png"&&action!="save_dev_plumesheet"&&action!="save_dev_packagesheet")return false;
    if(!app||!app->designer)throw std::runtime_error("请先创建零件");const auto& project=app->designer->project;auto check=validate_part_project(project,action!="save_dev_plumesheet");if(!flag(check,"valid"))throw std::runtime_error(check["errors"].dump());
    if(action=="save_dev_svg"){write_text(path,project_svg(project));return true;}
    if(action=="save_dev_png"){Raster raster(512,512);fit(raster,visible_rings(project),project["properties"]);part(raster,project,double(app->get_meta("designer_light",-48.)));if(raster.image->save_png(path)!=OK)throw std::runtime_error("PNG 保存失败");return true;}
    if(action!="save_dev_packagesheet"&&!project["effects"].contains("plume"))throw std::runtime_error("当前零件没有循环尾焰");auto no_plume=default_plume("none",number(project["properties"],"width",2));const auto& plume=project["effects"].contains("plume")?project["effects"]["plume"]:no_plume;constexpr int count=32,cell=192;
    // Two streaming passes retain one bounded frame, rather than 32 JSON meshes.
    double min_x=1e9,min_y=1e9,max_x=-1e9,max_y=-1e9;auto include=[&](double x,double y){min_x=std::min(min_x,x);min_y=std::min(min_y,y);max_x=std::max(max_x,x);max_y=std::max(max_y,y);};
    for(const auto& ring:visible_rings(project))for(const auto& point:ring)include(number(point,"x"),number(point,"y"));
    for(int i=0;i<count;++i){auto frame=plume_frame(plume,number(plume,"loopSeconds",2)*i/count,24);for(const auto& emitter:frame["emitters"])for(const auto& layer:emitter["layers"]){for(const auto& strip:layer["strips"])for(const auto& point:strip["points"])include(number(point,"x"),number(point,"y"));for(const auto& particle:layer["particles"]){const auto& at=particle["position"];double radius=std::max(number(particle,"radius"),number(particle,"glowRadius"));include(number(at,"x")-radius,number(at,"y")-radius);include(number(at,"x")+radius,number(at,"y")+radius);}}}
    Json bounds=Json::array();if(max_x>=min_x&&max_y>=min_y)bounds_rectangle(bounds,min_x,min_y,std::max(.02,max_x-min_x),std::max(.02,max_y-min_y));

    Raster raster(cell*8,cell*4);raster.width=cell;raster.height=cell;fit(raster,bounds,project["properties"]);const double ox=raster.x,oy=raster.y;Json manifest={{"schema","moonflight.plume-sheet"},{"columns",8},{"rows",4},{"frameWidth",cell},{"frameHeight",cell},{"frames",count},{"durationSeconds",number(plume,"loopSeconds",2)},{"frameRate",count/number(plume,"loopSeconds",2)},{"loop",true}};
    for(int i=0;i<count;++i){raster.left=(i%8)*cell;raster.top=(i/8)*cell;raster.x=ox;raster.y=oy;part(raster,project,double(app->get_meta("designer_light",-48.)));auto frame=plume_frame(plume,number(plume,"loopSeconds",2)*i/count,24);for(const auto& emitter:frame["emitters"])for(const auto& layer:emitter["layers"]){for(const auto& strip:layer["strips"]){auto rgb=strip["color"];Color color(float(rgb[0].get<double>()),float(rgb[1].get<double>()),float(rgb[2].get<double>()),float(number(strip,"alpha")));raster.fill(Json::array({strip["points"]}),[&](double x,double y){if(!strip.contains("colors")||strip["colors"].size()!=4)return color;const auto& points=strip["points"];const auto& colors=strip["colors"];for(const auto& indices:{std::array<int,3>{0,1,2},std::array<int,3>{0,2,3}}){Vec2d a{number(points[indices[0]],"x"),number(points[indices[0]],"y")},b{number(points[indices[1]],"x"),number(points[indices[1]],"y")},c{number(points[indices[2]],"x"),number(points[indices[2]],"y")};auto ab=b-a,ac=c-a,ap=Vec2d{x,y}-a;double determinant=ab.x*ac.y-ab.y*ac.x;if(std::abs(determinant)<1e-14)continue;double u=(ap.x*ac.y-ap.y*ac.x)/determinant,v=(ab.x*ap.y-ab.y*ap.x)/determinant,w=1-u-v;if(u>=-1e-6&&v>=-1e-6&&w>=-1e-6){Color result;for(int channel=0;channel<4;++channel)result[channel]=float(w*colors[indices[0]][channel].get<double>()+u*colors[indices[1]][channel].get<double>()+v*colors[indices[2]][channel].get<double>());return result;}}return color;});}for(const auto& particle:layer["particles"]){const auto& rgb=particle["color"];const auto& position=particle["position"];auto at=raster.pixel({number(position,"x"),number(position,"y")});auto disk=[&](double radius_m,double alpha){if(alpha<=0)return;double radius=std::max(.5,radius_m*raster.scale);int low_x=std::max(raster.left,int(at.x-radius)),high_x=std::min(raster.left+cell,int(at.x+radius+1)),low_y=std::max(raster.top,int(at.y-radius)),high_y=std::min(raster.top+cell,int(at.y+radius+1));raster.consume(size_t(std::max(0,high_x-low_x))*size_t(std::max(0,high_y-low_y)));for(int py=low_y;py<high_y;++py)for(int px=low_x;px<high_x;++px){double fraction=Vector2(float(px)+.5f,float(py)+.5f).distance_to(at)/radius;if(fraction<1)raster.blend(px,py,Color(float(rgb[0].get<double>()),float(rgb[1].get<double>()),float(rgb[2].get<double>()),float(alpha*(1-fraction))));}};disk(number(particle,"glowRadius"),number(particle,"glowAlpha"));disk(number(particle,"radius"),number(particle,"alpha"));}}}
    if(raster.image->save_png(path)!=OK)throw std::runtime_error("尾焰序列 PNG 保存失败");write_text(path+String(".json"),manifest.dump(2));return true;
}
}
