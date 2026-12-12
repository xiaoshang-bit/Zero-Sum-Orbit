#include "part_limits.hpp"
#include "panels.hpp"
#include "thermal.hpp"
#include "armor_frame.hpp"
#include <set>
#include <sstream>
#include <iomanip>
#include <numeric>
#include <cctype>
namespace moonflight {
namespace {
bool alive(const Json& p){return flag(p,"attached",true)&&!flag(p,"destroyed");}
const Json& meta(const Json& p){return p.at("cppPanelLeaf");}
std::string leaf_id(const std::string& group,int index){if(index==0)return group;uint64_t hash=1469598103934665603ULL;for(unsigned char ch:group){hash^=ch;hash*=1099511628211ULL;}std::ostringstream out;out<<"p-leaf-"<<std::hex<<hash<<"-"<<std::dec<<index;return out.str();}
bool finite_field(const Json& j,const char* key,double lo,double hi){auto i=j.find(key);return i!=j.end()&&i->is_number()&&std::isfinite(i->get<double>())&&i->get<double>()>=lo&&i->get<double>()<=hi;}
bool integral_field(const Json& j,const char* key,int lo,int hi){return finite_field(j,key,lo,hi)&&std::floor(number(j,key))==number(j,key);}
bool panel_type(const Catalog& c,const Json& p){auto i=c.parts.find(text(p,"typeId"));return i!=c.parts.end()&&(text(*i,"category")=="thermal"||number(*i,"peakPowerW")>0);}
double mean(const std::array<double,PANEL_THERMAL_NODES>& a){return std::accumulate(a.begin(),a.end(),0.)/a.size();}
double conductance(const Json& p,const Json& d){
    // Effective axial conductance, W m/K. Includes heat-pipe/loop transport in
    // a reduced engineering model, rather than asserting measured hardware data.
    double axial=text(d,"category")=="thermal"?240.:1.5;
    auto material=text(p,"radiatorMaterialId");if(material=="graphene-tube")axial=360.;else if(material=="graphite-copper")axial=300.;else if(material=="nb-zr")axial=160.;
    return axial*std::max(.05,number(d,"designWidth",number(d,"width")));
}
}
bool is_panel_leaf(const Json& p){return p.contains("cppPanelLeaf");}
double panel_root_sign(const Json& p){return is_panel_leaf(p)?number(meta(p),"rootSign",-1):number(p,"panelRootSign",number(p,"cppPanelRootSign",-1));}
void validate_panel_root_sign(const Json& p){for(const char* key:{"panelRootSign","cppPanelRootSign"})if(p.contains(key)&&(!finite_field(p,key,-1,1)||std::abs(number(p,key))!=1))throw std::invalid_argument("Invalid panel mounting end");}
double panel_mount_root_sign(const Catalog& c,const Json& p,const Json& parts){
    if(is_panel_leaf(p)||p.contains("panelRootSign")||p.contains("cppPanelRootSign"))return panel_root_sign(p);
    if(!panel_type(c,p))return -1.;const auto& d=c.definition(p);double sign=-1,best=1e100,span=number(d,"designSpanHeight",number(d,"height"));
    const double angle=number(p,"angle"),reflection=flag(p,"mirrored")?-1.:1.;
    for(const auto& q:parts){if(text(q,"id")==text(p,"id")||panel_type(c,q)||!alive(q)||is_armor_frame(q))continue;
        const auto& target=c.definition(q);auto v=rotate(Vec2d{number(q,"x")-number(p,"x"),number(q,"y")-number(p,"y")},-angle);v.y*=reflection;
        const double relative=number(q,"angle")-angle,half_x=(std::abs(std::cos(relative))*number(target,"width")+std::abs(std::sin(relative))*number(target,"height"))/2,half_y=(std::abs(std::sin(relative))*number(target,"width")+std::abs(std::cos(relative))*number(target,"height"))/2;
        for(double end:{-1.,1.}){const double dx=std::max(0.,std::abs(v.x)-half_x-number(d,"width")/2),dy=std::max(0.,std::abs(v.y-end*span/2)-half_y);const double gap=std::hypot(dx,dy);if(gap>.05)continue;const double distance=std::hypot(v.x,v.y-end*span/2);if(distance<best){best=distance;sign=end;}}
    }return sign;
}
Vec2d panel_root_position(const Catalog& c,const Json& p,const Json& parts){const auto& d=c.definition(p);double y=panel_mount_root_sign(c,p,parts)*number(d,"designSpanHeight",number(d,"height"))/2;if(flag(p,"mirrored"))y=-y;return Vec2d{number(p,"x"),number(p,"y")}+rotate({0,y},number(p,"angle"));}
void preserve_panel_root(const Catalog& c,Json& next,const Json& previous,const Json& parts){
    if(!panel_type(c,next)||is_panel_leaf(next)||text(next,"typeId")!=text(previous,"typeId"))return;
    if(next.value("size",Json())==previous.value("size",Json())&&number(next,"panelCount",1)==number(previous,"panelCount",1))return;
    for(const char* key:{"x","y","angle","mirrored"})if(next.value(key,Json())!=previous.value(key,Json()))return;
    auto root=panel_root_position(c,previous,parts);next["panelRootSign"]=panel_mount_root_sign(c,previous,parts);auto changed=panel_root_position(c,next,parts);next["x"]=number(next,"x")+root.x-changed.x;next["y"]=number(next,"y")+root.y-changed.y;
}
Vec2d panel_material_position(const Json& p,const Json& d,Vec2d local,double sign){double h=number(d,"height"),root=number(d,"centerOffsetY")+sign*h/2,offset=number(p,"panelTextureOffsetM");if(is_panel_leaf(p))offset+=number(meta(p),"index")*h;return {local.x,offset+sign*(root-local.y)};}
void validate_panel_leaf(const Json& p){
    if(!is_panel_leaf(p))return;const auto& m=meta(p);
    if(!m.is_object()||!integral_field(m,"index",0,31)||!integral_field(m,"count",2,32)||number(m,"index")>=number(m,"count")||!finite_field(m,"rootSign",-1,1)||std::abs(number(m,"rootSign"))!=1||!finite_field(m,"originX",-250,250)||!finite_field(m,"originY",-250,250)||!finite_field(m,"width",.05,100)||!finite_field(m,"height",.05,100)||number(p,"panelCount",1)!=1||text(m,"groupId").empty()||text(m,"groupId").size()>40||text(p,"id")!=leaf_id(text(m,"groupId"),int(number(m,"index"))))throw std::invalid_argument("Invalid independent panel leaf");
    const auto group=text(m,"groupId");if(group[0]!='p')throw std::invalid_argument("Invalid panel group ID");for(unsigned char ch:group)if(!std::isalnum(ch)&&ch!='_'&&ch!='-')throw std::invalid_argument("Invalid panel group ID");
    if(!p.contains("size")||number(p["size"],"width")!=number(m,"width")||number(p["size"],"height")!=number(m,"height"))throw std::invalid_argument("Panel leaf design size mismatch");
}
void apply_panel_leaf_definition(const Json& p,Json& d){
    if(!is_panel_leaf(p))return;validate_panel_leaf(p);const auto& m=meta(p);const int count=int(number(m,"count"));
    double h=number(m,"height"),f=std::clamp(number(p,text(d,"category")=="thermal"?"radiatorDeployment":"solarDeployment",1),0.,1.),pitch=std::min(.12,std::max(.003,h*.06))+(h-std::min(.12,std::max(.003,h*.06)))*f;
    d["height"]=pitch;d["centerOffsetY"]=0;d["designHeight"]=h;d["designSpanHeight"]=h;d["retractable"]=true;d["deployment"]=f;d["dryMassKg"]=number(d,"dryMassKg")+.8*number(d,"panelAreaM2");
    if(text(d,"category")=="thermal"){double reduction=2.*(1.-1./count);d["powerW"]=std::max(0.,number(d,"powerW")-reduction);d["idlePowerW"]=std::max(0.,number(d,"idlePowerW")-reduction);}
}
bool panel_connection_allowed(const Json& a,const Json& b){
    bool x=is_panel_leaf(a),y=is_panel_leaf(b);if(!x&&!y)return true;
    if(x&&y&&text(meta(a),"groupId")==text(meta(b),"groupId"))return std::abs(number(meta(a),"index")-number(meta(b),"index"))==1;
    return (!x||number(meta(a),"index")==0)&&(!y||number(meta(b),"index")==0);
}
bool panel_hinge_connected(const Json& a,const Json& b){return is_panel_leaf(a)&&is_panel_leaf(b)&&text(meta(a),"groupId")==text(meta(b),"groupId")&&std::abs(number(meta(a),"index")-number(meta(b),"index"))==1;}
Json expand_panel_parts(const Catalog& c,const Json& parts){
    Json result=Json::array();std::set<std::string> ids;for(const auto& p:parts)ids.insert(text(p,"id"));
    for(const auto& p:parts){validate_panel_root_sign(p);if(p.contains("cppPanelRootSign")&&!panel_type(c,p))throw std::invalid_argument("Panel mounting end on non-panel");if(is_panel_leaf(p)||!panel_type(c,p)){result.push_back(p);continue;}
        if(number(p,"panelCount",1)<2){Json single=p;if(!single.contains("cppPanelRootSign"))single["cppPanelRootSign"]=panel_mount_root_sign(c,p,parts);result.push_back(std::move(single));continue;}
        const auto& d=c.definition(p);int count=int(number(d,"panelCount"));double w=number(d,"designWidth"),h=number(d,"designHeight"),sign=panel_mount_root_sign(c,p,parts);
        // The closest non-panel mount chooses the fixed end. No external weld
        // is fabricated at intermediate leaves, even if their envelopes touch.
        for(int i=0;i<count;++i){Json leaf=p;leaf.erase("cppPanelRootSign");std::string id=leaf_id(text(p,"id"),i);if(i&&ids.count(id))throw std::invalid_argument("Panel leaf ID collides with authored part");ids.insert(id);leaf["id"]=id;leaf["panelCount"]=1;leaf["size"]={{"width",w},{"height",h}};leaf["cppPanelLeaf"]={{"groupId",text(p,"id")},{"index",i},{"count",count},{"rootSign",sign},{"originX",number(p,"x")},{"originY",number(p,"y")},{"width",w},{"height",h}};
            // Every equal-size leaf has the strength of a standalone panel.
            // Legacy aggregate damage maps as its health fraction per leaf;
            // adding leaves must not make every individual panel more fragile.
            // A legacy aggregate temperature is an energy-equivalent uniform
            // initial condition, not an invented pre-existing axial gradient.
            result.push_back(std::move(leaf));}
    }update_panel_leaf_poses(result);return result;
}
void update_panel_leaf_poses(Json& parts){
    for(auto& p:parts)if(is_panel_leaf(p)){const auto& m=meta(p);double h=number(m,"height"),count=number(m,"count"),index=number(m,"index"),sign=number(m,"rootSign"),f=std::clamp(number(p,p.contains("radiatorDeployment")?"radiatorDeployment":"solarDeployment",1),0.,1.),folded=std::min(.12,std::max(.003,h*.06)),pitch=folded+(h-folded)*f;double y=sign*(count*h/2-(index+.5)*pitch);if(flag(p,"mirrored"))y=-y;auto delta=rotate({0,y},number(p,"angle"));p["x"]=number(m,"originX")+delta.x;p["y"]=number(m,"originY")+delta.y;}
}
Json collapse_panel_parts(const Catalog& c,const Json& parts){
    Json out=Json::array();std::set<std::string> used;
    for(const auto& p:parts){if(!is_panel_leaf(p)){auto design=p;design.erase("cppPanelRootSign");out.push_back(std::move(design));continue;}auto group=text(meta(p),"groupId");if(used.count(group))continue;used.insert(group);std::map<int,const Json*> leaves;for(const auto& q:parts)if(is_panel_leaf(q)&&text(meta(q),"groupId")==group)leaves[int(number(meta(q),"index"))]=&q;
        for(auto it=leaves.begin();it!=leaves.end();){auto first=it;int end=it->first;while(std::next(it)!=leaves.end()&&std::next(it)->first==end+1){++it;end=it->first;}Json restored=*first->second;const auto m=meta(restored);int count=end-first->first+1;double h=number(m,"height"),sign=number(m,"rootSign");auto offset=rotate({0,sign*(number(m,"count")*h/2-(first->first+count/2.)*h)*(flag(restored,"mirrored")?-1:1)},number(restored,"angle"));restored["x"]=number(m,"originX")+offset.x;restored["y"]=number(m,"originY")+offset.y;restored["panelCount"]=count;restored.erase("cppPanelLeaf");strip_panel_thermal(restored);out.push_back(std::move(restored));++it;}
    }return out;
}
Json normalize_panel_runtime_blueprint(const Catalog& c,const Json& bp){
    for(const auto& p:bp.at("parts")){validate_panel_root_sign(p);if(p.contains("cppPanelRootSign")&&!panel_type(c,p))throw std::invalid_argument("Panel mounting end on non-panel");}
    bool expanded=false;for(const auto& p:bp.at("parts"))expanded=expanded||is_panel_leaf(p);if(!expanded)return c.normalize_blueprint(bp);
    if(bp.at("parts").size()>MAX_RUNTIME_PARTS)throw std::invalid_argument("Too many runtime panel leaves");std::set<std::string> groups,ids;size_t regular=0,frames=0;Json normalized=Json::array();std::map<std::string,Json> group_designs;
    for(const auto& p:bp.at("parts")){if(!ids.insert(text(p,"id")).second)throw std::invalid_argument("Duplicate runtime part");if(is_panel_leaf(p)){validate_panel_leaf(p);for(const char* field:{"x","y"})if(!finite_field(p,field,-3500,3500))throw std::invalid_argument("Invalid panel leaf position");if(!panel_type(c,p))throw std::invalid_argument("Panel leaf metadata on non-panel");groups.insert(text(meta(p),"groupId"));}else if(is_armor_frame(p))++frames;else ++regular;
        Json single=p;if(is_panel_leaf(single)){Json design=meta(p);design.erase("index");design["typeId"]=p["typeId"];design["angle"]=number(p,"angle");design["mirrored"]=flag(p,"mirrored");auto group=text(meta(p),"groupId");auto found=group_designs.find(group);if(found!=group_designs.end()&&found->second!=design)throw std::invalid_argument("Inconsistent independent panel group");group_designs[group]=std::move(design);single["x"]=0;single["y"]=0;}Json single_bp={{"rootId",single["id"]},{"parts",Json::array({single})}};if(bp.contains("cppLegacyFrameLayoutPolicy"))single_bp["cppLegacyFrameLayoutPolicy"]=bp["cppLegacyFrameLayoutPolicy"];auto value=c.normalize_blueprint(single_bp)["parts"][0];if(is_panel_leaf(value)){value["x"]=p["x"];value["y"]=p["y"];}normalized.push_back(std::move(value));}
    if(regular+groups.size()+frames>MAX_BLUEPRINT_PARTS)throw std::invalid_argument("Too many authored runtime parts");Json out=bp;out.erase("cppLegacyFrameLayoutPolicy");out["parts"]=std::move(normalized);out["format"]="orbital-flight-blueprint";out["version"]=5;if(!ids.count(text(out,"rootId")))out["rootId"]=out["parts"][0]["id"];return out;
}
void initialize_panel_thermal(Json& p,const Json& d){if(number(d,"panelAreaM2")<=0)return;if(!p.contains("cppPanelThermal")){double t=number(p,"temperatureK",285);p["cppPanelThermal"]={{"version",1},{"nodesK",Json::array({t,t,t,t})}};}validate_panel_thermal(p);}
void validate_panel_thermal(const Json& p){validate_panel_root_sign(p);if(!p.contains("cppPanelThermal"))return;const auto& field=p["cppPanelThermal"];if(!field.is_object()||number(field,"version")!=1||!field.contains("nodesK")||!field["nodesK"].is_array()||field["nodesK"].size()!=PANEL_THERMAL_NODES)throw std::invalid_argument("Invalid panel temperature field");for(const auto& t:field["nodesK"])if(!t.is_number()||!std::isfinite(t.get<double>())||t.get<double>()<3||t.get<double>()>20000)throw std::invalid_argument("Invalid panel node temperature");}
void strip_panel_thermal(Json& p){p.erase("cppPanelThermal");p.erase("cppPanelRootSign");}
bool panel_has_root_circuit(const Json& p){return !is_panel_leaf(p)||number(meta(p),"index")==0;}
double panel_actuator_share(const Json& p){return is_panel_leaf(p)?1./number(meta(p),"count"):1.;}
bool set_panel_group_deployed(Json& parts,const std::string& id,bool deployed){Json* selected=nullptr;for(auto& p:parts)if(text(p,"id")==id){selected=&p;break;}if(!selected)return false;const std::string group=is_panel_leaf(*selected)?text(meta(*selected),"groupId"):"";const char* key=selected->contains("radiatorDeployed")?"radiatorDeployed":"solarDeployed";for(auto& p:parts)if(alive(p)&&(&p==selected||!group.empty()&&is_panel_leaf(p)&&text(meta(p),"groupId")==group))p[key]=deployed;return true;}
std::array<double,PANEL_THERMAL_NODES> panel_temperature_nodes(const Json& p){std::array<double,PANEL_THERMAL_NODES> result;result.fill(number(p,"temperatureK",285));auto f=p.find("cppPanelThermal");if(f==p.end()||!f->is_object()||!f->contains("nodesK")||!(*f)["nodesK"].is_array()||(*f)["nodesK"].size()!=PANEL_THERMAL_NODES)return result;for(int i=0;i<PANEL_THERMAL_NODES;++i)result[i]=(*f)["nodesK"][i].get<double>();double delta=number(p,"temperatureK",mean(result))-mean(result);for(auto& t:result)t=std::clamp(t+delta,3.,20000.);return result;}
double panel_local_temperature(const Json& p,double coordinate){auto field=panel_temperature_nodes(p);double at=std::clamp(coordinate,0.,1.)*(PANEL_THERMAL_NODES-1);int i=int(at);return field[i]*(1-(at-i))+field[std::min(i+1,PANEL_THERMAL_NODES-1)]*(at-i);}
double panel_radiated_power_w(const Json& p,const Json& d){double area=2*number(d,"panelAreaM2")*std::clamp(number(d,"deployment",1),0.,1.)*std::clamp(number(p,"health",number(d,"hp",1))/std::max(1e-12,number(d,"hp",1)),0.,1.),sum=0;for(double t:panel_temperature_nodes(p))sum+=std::max(0.,std::pow(t,4)-81.);return std::clamp(number(d,"emissivity",.8),0.,1.)*5.670374419e-8*area*sum/PANEL_THERMAL_NODES;}
void advance_panel_thermal(std::vector<PanelHeatInput>& inputs,double dt,bool never){
    struct Cell {double capacity,temperature,axial,dx;};std::vector<Cell> cells;cells.reserve(inputs.size()*PANEL_THERMAL_NODES);std::map<std::pair<std::string,int>,size_t> groups;std::vector<double> edge;
    for(size_t index=0;index<inputs.size();++index){auto& in=inputs[index];auto field=panel_temperature_nodes(*in.part);double delta=in.source_temperature_k-mean(field);double length=number(*in.definition,"designHeight",number(*in.definition,"height")),dx=std::max(.001,length/PANEL_THERMAL_NODES),axial=conductance(*in.part,*in.definition);for(int i=0;i<PANEL_THERMAL_NODES;++i){double t=field[i]+delta+(i==0?in.circuit_delta_k*PANEL_THERMAL_NODES:0);cells.push_back({std::max(1.,in.capacity_j_k)/PANEL_THERMAL_NODES,never?285:t,axial,dx});edge.push_back(i?axial/dx:0.);}if(is_panel_leaf(*in.part))groups[{text(meta(*in.part),"groupId"),int(number(meta(*in.part),"index"))}]=index;}
    // Each intact consecutive leaf forms a chain. Sorting cells below keeps
    // the tridiagonal solve linear even after destruction removes middle leaves.
    std::vector<size_t> order;std::set<size_t> emitted;for(size_t index=0;index<inputs.size();++index){if(emitted.count(index))continue;std::vector<size_t> chain{index};if(is_panel_leaf(*inputs[index].part)){auto group=text(meta(*inputs[index].part),"groupId");int start=int(number(meta(*inputs[index].part),"index"));while(groups.count({group,start-1}))--start;chain.clear();for(int k=start;groups.count({group,k});++k)chain.push_back(groups[{group,k}]);}for(size_t leaf:chain){if(!emitted.insert(leaf).second)continue;for(int k=0;k<PANEL_THERMAL_NODES;++k)order.push_back(leaf*PANEL_THERMAL_NODES+k);}}
    std::vector<double> diagonal(order.size()),rhs(order.size()),upper(order.size()),conduct(order.size());
    for(size_t i=0;i<order.size();++i){size_t old=order[i];const auto& cell=cells[old];double g=old%PANEL_THERMAL_NODES?edge[old]:0;if(old%PANEL_THERMAL_NODES==0&&i&&panel_hinge_connected(*inputs[order[i-1]/PANEL_THERMAL_NODES].part,*inputs[old/PANEL_THERMAL_NODES].part)){const auto& prev=cells[order[i-1]];g=1./(.5*prev.dx/prev.axial+.5*cell.dx/cell.axial+1./25.);}conduct[i]=g;diagonal[i]=cell.capacity;rhs[i]=cell.capacity*cell.temperature;if(i&&g>0){double v=dt*g;diagonal[i]+=v;diagonal[i-1]+=v;upper[i-1]=-v;}}
    for(size_t i=1;i<order.size();++i){double lower=-dt*conduct[i],factor=lower/diagonal[i-1];diagonal[i]-=factor*upper[i-1];rhs[i]-=factor*rhs[i-1];}if(!order.empty()){rhs.back()/=diagonal.back();for(size_t i=order.size()-1;i>0;--i)rhs[i-1]=(rhs[i-1]-upper[i-1]*rhs[i])/diagonal[i-1];}for(size_t i=0;i<order.size();++i)cells[order[i]].temperature=rhs[i];
    for(size_t index=0;index<inputs.size();++index){auto& in=inputs[index];Json field=Json::array();double sum=0,radiated=0;for(int k=0;k<PANEL_THERMAL_NODES;++k){const auto& cell=cells[index*PANEL_THERMAL_NODES+k];double t=never?285:passive_thermal_step(cell.temperature,cell.capacity,0,in.radiating_area_m2/PANEL_THERMAL_NODES,in.emissivity,dt);field.push_back(t);sum+=t;if(!never)radiated+=std::max(0.,cell.capacity*(cell.temperature-t));}(*in.part)["cppPanelThermal"]={{"version",1},{"nodesK",std::move(field)}};(*in.part)["temperatureK"]=sum/PANEL_THERMAL_NODES;(*in.part)["lastRadiatedHeatW"]=radiated/std::max(dt,1e-12);}
}
}
