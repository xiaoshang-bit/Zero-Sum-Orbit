#include "fusion_structure.hpp"
#include "fusion_geometry.hpp"
#include <array>
#include <numeric>
#include <stdexcept>

namespace moonflight {
namespace {
using Cell = FusionRings::value_type;
constexpr double eps=1.e-8, min_area=1.e-9;
// Bound both collision work and serialized complexity, including saves
// containing many closely spaced partial perforations on one engine.
constexpr size_t max_cells=1536,max_vertices=6144,max_sides=64;

double det(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
double area(const Cell& p){
    double twice=0.;
    for(size_t i=2;i<p.size();++i)twice+=det(p[i-1]-p[0],p[i]-p[0]);
    return .5*twice;
}
double projected(const FusionRings& rings){
    double result=0.;
    for(const auto& p:rings)result+=area(p);
    return result;
}
struct Bounds {
    double l=INFINITY,b=INFINITY,r=-INFINITY,t=-INFINITY;
    explicit Bounds(const Cell& p){
        for(auto q:p){
            l=std::min(q.x,l);r=std::max(q.x,r);
            b=std::min(q.y,b);t=std::max(q.y,t);
        }
    }
    bool meets(const Bounds& a)const{
        return r>=a.l-eps&&l<=a.r+eps&&t>=a.b-eps&&b<=a.t+eps;
    }
};
void clean(Cell& p){
    for(size_t i=0;p.size()>=3&&i<p.size();){
        auto a=p[(i+p.size()-1)%p.size()],b=p[i],c=p[(i+1)%p.size()];
        auto ac=c-a;
        if(std::abs(det(ac,b-a))<=eps*ac.length()){
            p.erase(p.begin()+i);
            if(i)--i;
        }else ++i;
    }
    if(p.size()<3||area(p)<min_area)p.clear();
}
bool contains(const Cell& p,Vec2d q){
    auto a=p.back();
    for(auto b:p){
        if(det(b-a,q-a)<-eps*(b-a).length())return false;
        a=b;
    }
    return true;
}
// Split both sides from the exact same crossings. Internal shared edges
// are later used for material connectivity, without a broad distance weld.
Cell bisect(Cell& p,Vec2d anchor,Vec2d edge){
    Cell in,out;
    const double tolerance=eps*edge.length();
    auto distance=[&](Vec2d q){double d=det(edge,q-anchor);return std::abs(d)<=tolerance?0.:d;};
    Vec2d a=p.back();double da=distance(a);
    for(auto b:p){
        const double db=distance(b);
        if((da<0.&&db>0.)||(da>0.&&db<0.)){
            const auto q=a+(b-a)*(da/(da-db));
            in.push_back(q);out.push_back(q);
        }
        if(db>=0.)in.push_back(b);
        if(db<=0.)out.push_back(b);
        a=b;da=db;
    }
    clean(in);clean(out);p=std::move(in);
    return out;
}
// Peel away the outside of each cutter half-plane. If the final
// intersection is empty, discard all temporary subdivisions. Repeating
// exactly the same shot cannot grow the saved mesh or bridge an old hole.
bool subtract(const Cell& source,const Cell& cutter,const Bounds& bounds,FusionRings& dst,FusionRings* removed=nullptr){
    const auto start=dst.size();
    if(bounds.meets(Bounds(source))){
        Cell inside=source;
        Vec2d a=cutter.back();
        for(auto b:cutter){
            auto outside=bisect(inside,a,b-a);
            if(inside.empty())break;
            if(!outside.empty())dst.push_back(std::move(outside));
            a=b;
        }
        if(!inside.empty()){
            if(removed)removed->push_back(std::move(inside));
            return true;
        }
        dst.resize(start);
    }
    dst.push_back(source);
    return false;
}
FusionRings stock_cells(const Json& d){
    auto raw=fusion_engine_geometry(d);
    for(auto& p:raw)if(area(p)<0.)std::reverse(p.begin(),p.end());
    std::stable_sort(raw.begin(),raw.end(),[](const Cell& a,const Cell& b){return area(a)>area(b);});
    FusionRings result;
    // The domes, tanks, collars and struts have overlapping projections.
    // Remove earlier silhouettes before accepting a new shape so area,
    // local opacity, inertia and detached mass are all counted once.
    for(size_t i=0;i<raw.size();++i){
        FusionRings pieces{raw[i]};
        for(size_t j=0;j<i&&!pieces.empty();++j){
            const Bounds bounds(raw[j]);
            if(!bounds.meets(Bounds(raw[i])))continue;
            FusionRings next;
            for(const auto& piece:pieces)subtract(piece,raw[j],bounds,next);
            pieces.swap(next);
        }
        for(auto& p:pieces)result.push_back(std::move(p));
    }
    return result;
}
struct Stock {double w=0.,h=0.,area=0.;FusionRings cells;};
const Stock& stock(const Json& def){
    static thread_local std::array<Stock,3> cache;
    const auto id=text(def,"fusionVariant");
    const double w=number(def,"width"),h=number(def,"height");
    if((id!="titan"&&id!="bronto"&&id!="z-pinch")||!(w>0.&&h>0.)||!std::isfinite(w+h))
        throw std::invalid_argument("Invalid fusion structure definition");
    auto& entry=cache[id=="titan"?0:id=="bronto"?1:2];
    if(entry.w!=w||entry.h!=h){
        auto pieces=stock_cells(def);
        entry={w,h,projected(pieces),std::move(pieces)};
    }
    return entry;
}
[[noreturn]] void invalid(){throw std::invalid_argument("Invalid fusion structure geometry");}
FusionRings unpack(const Json& data){
    if(!data.is_array()||data.size()>max_cells)invalid();
    size_t vertices=0;FusionRings result;result.reserve(data.size());
    for(const auto& record:data){
        vertices+=record.size();
        if(!record.is_array()||record.size()<3||record.size()>max_sides||vertices>max_vertices)invalid();
        auto& p=result.emplace_back();p.reserve(record.size());
        for(const auto& v:record){
            if(!v.is_array()||v.size()!=2||!v[0].is_number()||!v[1].is_number())invalid();
            p.push_back({v[0].get<double>(),v[1].get<double>()});
        }
    }
    return result;
}
bool welded(const Cell& p,const Cell& q){
    auto a=p.back();
    for(auto b:p){
        const auto e=b-a;
        const double len=e.length();
        if(len>eps){
            const auto u=e/len;
            auto c=q.back();
            for(auto d:q){
                if(std::abs(det(u,c-a))<eps&&std::abs(det(u,d-a))<eps){
                    // Opposite winding along a nonzero common interface.
                    if(std::min(len,(c-a).dot(u))-std::max(0.,(d-a).dot(u))>eps)return true;
                }
                c=d;
            }
        }
        a=b;
    }
    return false;
}
template<class Join>
void for_each_weld(const FusionRings& rings,const Json& def,Join connect){
    const size_t count=rings.size();
    std::vector<Bounds> boxes;boxes.reserve(count);
    for(const auto& p:rings)boxes.emplace_back(p);
    // Sweep along the engine axis. Only neighbouring cells can meet, even
    // when a long series of small impacts has subdivided a single plate.
    std::vector<size_t> order(count);std::iota(order.begin(),order.end(),size_t(0));
    std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return boxes[a].l<boxes[b].l;});
    for(size_t a=0;a<count;++a){
        const auto i=order[a];
        for(size_t b=a+1;b<count;++b){
            const auto j=order[b];
            if(boxes[j].l>boxes[i].r+eps)break;
            if(boxes[i].meets(boxes[j])&&welded(rings[i],rings[j]))
                connect(i,j);
        }
    }
    if(text(def,"fusionVariant")=="titan"){
        // Nominal end fittings omitted from the Titan collision drawing.
        // A fitting joins its two original faces only while BOTH survive.
        // No tolerance is applied to a new fracture elsewhere.
        auto join=[&](double station_a,double station_b,double y){
            auto point=[&](double s){return Vec2d{number(def,"width")*(.5-(s-164.)/425.),y*number(def,"height")/726.};};
            size_t one=count,two=count;
            for(size_t i=0;i<count;++i){
                if(contains(rings[i],point(station_a)))one=i;
                if(contains(rings[i],point(station_b)))two=i;
            }
            if(one<count&&two<count)connect(one,two);
        };
        for(double y:{-152.,152.})join(415.,416.,y);
        join(428.5,429.,0.);
        join(470.,471.,0.);
    }
}

// Divide the authored hull once at hardware stations. Two braces in a
// shared bay are still independent unless they have a welded interface.
struct ModuleLayout {
    double w=0.,h=0.;
    std::vector<FusionRings> faces;
    std::vector<std::vector<size_t>> links;
    std::vector<double> areas;
};
void split_at(FusionRings& rings,double value,bool vertical){
    const size_t count=rings.size();
    for(size_t i=0;i<count;++i){
        const Bounds box(rings[i]);
        if((vertical?box.l:box.b)>=value-eps||(vertical?box.r:box.t)<=value+eps)continue;
        auto other=vertical?bisect(rings[i],{value,0.},{0.,1.}):bisect(rings[i],{0.,value},{1.,0.});
        if(!other.empty()){
            if(rings[i].empty())rings[i]=std::move(other);
            else rings.push_back(std::move(other));
        }
    }
}
ModuleLayout build_layout(const Json& def,const Stock& source){
    const auto id=text(def,"fusionVariant");
    const bool titan=id=="titan",pinch=id=="z-pinch";
    const double nose=titan?164.:pinch?24.:153.,exit=titan?589.:pinch?732.:632.;
    const double sy=source.h/(titan?726.:pinch?91.:648.);
    std::vector<double> stations,lateral;
    if(pinch){
        stations={81.,120.,162.};
        // Independent rails and centre conduit between consecutive coils.
        for(int i=0;i<15;++i){
            stations.push_back(179.5+i*25.5);
            stations.push_back(182.5+i*25.5);
        }
        stations.insert(stations.end(),{560.,598.,624.2,659.7,695.2});
        // A strike on an outer collar does not sever the central conduit.
        lateral={-7.,7.};
    }else if(titan){
        stations={177.,207.,239.,298.,336.,397.,416.,429.,446.,471.,481.,516.,568.};
        lateral={-218.,-71.,71.,218.};
    }else{
        // Keep a dome panel loss clear of the three feed spheres. The
        // narrow transition bay ends beyond their aft tangent at 336.5.
        stations={191.,210.,227.,254.,300.25,322.,337.,369.,397.,451.,500.,548.,587.};
        lateral={-190.,-116.,-42.,42.,116.,190.};
    }
    for(auto& station:stations)station=source.w*(.5-(station-nose)/(exit-nose));
    std::reverse(stations.begin(),stations.end());
    for(auto& y:lateral)y*=sy;
    FusionRings cells=source.cells;
    for(double x:stations)split_at(cells,x,true);
    for(double y:lateral)split_at(cells,y,false);
    if(std::abs(projected(cells)-source.area)>1.e-7*source.area)invalid();
    std::vector<size_t> bin,parent;
    for(const auto& cell:cells){
        Vec2d center{};
        for(auto v:cell)center=center+v;
        center=center/double(cell.size());
        const size_t column=std::upper_bound(stations.begin(),stations.end(),center.x)-stations.begin();
        const size_t row=std::upper_bound(lateral.begin(),lateral.end(),center.y)-lateral.begin();
        bin.push_back(column*(lateral.size()+1)+row);
        parent.push_back(parent.size());
    }
    auto root=[&](size_t i){
        while(i!=parent[i]){parent[i]=parent[parent[i]];i=parent[i];}
        return i;
    };
    std::vector<std::pair<size_t,size_t>> edges;
    for_each_weld(cells,def,[&](size_t i,size_t j){
        if(bin[i]==bin[j])parent[root(i)]=root(j);
        else edges.emplace_back(i,j);
    });
    ModuleLayout result;
    result.w=source.w;result.h=source.h;
    std::vector<size_t> index(cells.size(),cells.size());
    for(size_t i=0;i<cells.size();++i){
        auto& group=index[root(i)];
        if(group==cells.size()){
            group=result.faces.size();
            result.faces.emplace_back();
        }
        result.faces[group].push_back(std::move(cells[i]));
    }
    result.links.resize(result.faces.size());
    for(const auto& group:result.faces)result.areas.push_back(projected(group));
    for(auto [i,j]:edges){
        size_t a=index[root(i)],b=index[root(j)];
        result.links[a].push_back(b);
        result.links[b].push_back(a);
    }
    return result;
}
const ModuleLayout& layout(const Json& def){
    const auto& source=stock(def);
    const auto id=text(def,"fusionVariant");
    static thread_local std::array<ModuleLayout,3> layouts;
    auto& l=layouts[id=="titan"?0:id=="bronto"?1:2];
    if(l.w!=source.w||l.h!=source.h)l=build_layout(def,source);
    return l;
}
const std::string& checked_mask(const Json& obj,const ModuleLayout& l){
    if(!obj.is_string())invalid();
    const auto& mask=obj.get_ref<const std::string&>();
    if(mask.size()!=l.faces.size()||mask.find_first_not_of("01")!=std::string::npos)invalid();
    return mask;
}
double distance2(const Cell& p,Vec2d q){
    double d=INFINITY;bool inside=true;
    Vec2d a=p.back();
    for(auto b:p){
        auto v=b-a,w=q-a;
        if(det(v,w)<0.)inside=false;
        auto r=w-v*std::clamp(w.dot(v)/std::max(1.e-20,v.dot(v)),0.,1.);
        d=std::min(d,r.dot(r));a=b;
    }
    return inside?0.:d;
}
FusionRings selected_faces(const ModuleLayout& l,const std::string& mask){
    FusionRings rings;
    for(size_t i=0;i<mask.size();++i)if(mask[i]=='1')
        rings.insert(rings.end(),l.faces[i].begin(),l.faces[i].end());
    return rings;
}
} // namespace

const std::vector<FusionRings>& fusion_module_cells(const Json& def){return layout(def).faces;}
std::vector<std::string> fusion_module_islands(const Json& part,const Json& def){
    const auto& l=layout(def);
    auto left=checked_mask(part.at("cppFusionModules"),l);
    std::vector<std::pair<double,std::string>> groups;
    for(size_t i=0;i<left.size();++i)if(left[i]=='1'){
        auto& group=groups.emplace_back(0.,std::string(left.size(),'0'));
        std::vector<size_t> stack{i};left[i]='0';
        while(!stack.empty()){
            const size_t j=stack.back();stack.pop_back();
            group.first+=l.areas[j];group.second[j]='1';
            for(auto k:l.links[j])if(left[k]=='1'){left[k]='0';stack.push_back(k);}
        }
    }
    std::stable_sort(groups.begin(),groups.end(),[](const auto& a,const auto& b){return a.first>b.first;});
    std::vector<std::string> result;
    for(auto& g:groups)result.push_back(std::move(g.second));
    return result;
}

FusionRings fusion_remaining(const Json& part,const Json& def){
    if(auto mask=part.find("cppFusionModules");mask!=part.end()){
        const auto& l=layout(def);
        return selected_faces(l,checked_mask(*mask,l));
    }
    auto it=part.find("cppFusionRings");
    return it==part.end()?stock(def).cells:unpack(*it);
}
Json fusion_rings_json(const FusionRings& rings){
    Json result=Json::array();
    for(const auto& cell:rings){
        Json ring=Json::array();
        for(auto p:cell)ring.push_back(Json::array({p.x,p.y}));
        result.push_back(std::move(ring));
    }
    return result;
}

// Direct cuts are used only by the lab's disassembly fixture. A real contact
// spends its work once on the nearest live module touched by the footprint.
static bool strike(Json& part,const Json& def,Vec2d point,double radius,double dose,bool thermal,bool direct){
    if(!def.contains("fusionVariant")||!(radius>0.)||!(dose>0.)||
       !std::isfinite(point.x+point.y)||!std::isfinite(radius+dose))return false;
    const auto& l=layout(def);
    const auto mask_it=part.find("cppFusionModules");
    const auto present=mask_it==part.end()?std::string(l.faces.size(),'1'):checked_mask(*mask_it,l);
    double closest=std::max(.0004,radius);closest*=closest;
    size_t selected=l.faces.size();
    std::vector<size_t> touched;
    for(size_t i=0;i<l.faces.size();++i)if(present[i]=='1'){
        for(const auto& ring:l.faces[i]){
            const double d=distance2(ring,point);
            if(d>closest)continue;
            if(direct){touched.push_back(i);break;}
            if(d<closest||selected==l.faces.size()){closest=d;selected=i;}
        }
        if(!direct&&closest==0.)break;
    }
    if(!direct&&selected!=l.faces.size())touched.push_back(selected);
    if(touched.empty())return false;
    const bool legacy=part.contains("cppFusionRings");
    if(!legacy&&mask_it==part.end())part["cppFusionModules"]=present;
    if(!direct){
        // Game calibration: a small hole can pierce a vessel and start
        // a leak well before enough joints fail to detach a whole panel.
        const double load=std::clamp(std::sqrt(std::sqrt(l.areas[selected])/(2.*radius)),1.,28.);
        auto& wear=part["cppFusionWear"];
        auto& damage=wear[std::to_string(selected)];
        const double total=(damage.is_number()?damage.get<double>():0.)+dose/load;
        if(total<1.-eps){damage=total;return false;}
    }
    bool changed=false;
    for(size_t index:touched){
        if(auto it=part.find("cppFusionWear");it!=part.end()){
            it->erase(std::to_string(index));
            if(it->empty())part.erase(it);
        }
        if(legacy){
            // Preserve dev118 holes and islands. Subtract only the failed
            // module, never replace old material by a pristine silhouette.
            auto old=unpack(part.at("cppFusionRings"));
            FusionRings removed;
            for(const auto& face:l.faces[index]){
                FusionRings next;
                const Bounds box(face);
                for(const auto& cell:old)subtract(cell,face,box,next,&removed);
                old.swap(next);
            }
            size_t vertices=0;
            for(const auto& cell:old)vertices+=cell.size()>max_sides?max_vertices+1:cell.size();
            if(removed.empty()||old.size()>max_cells||vertices>max_vertices)continue;
            part["cppFusionRings"]=fusion_rings_json(old);
            if(!thermal){
                const auto ejecta=fusion_rings_json(removed);
                for(const auto& cell:ejecta)part["cppFusionEjecta"].push_back(cell);
            }
        }else{
            part.at("cppFusionModules").get_ref<std::string&>()[index]='0';
            if(!thermal){
                if(!part.contains("cppFusionEjecta"))part["cppFusionEjecta"]=std::string(present.size(),'0');
                part.at("cppFusionEjecta").get_ref<std::string&>()[index]='1';
            }
        }
        changed=true;
    }
    if(changed)part["cppFusionSplitPending"]=true;
    return changed;
}
bool wear_fusion_module(Json& part,const Json& def,Vec2d point,double radius,double dose,bool thermal){
    return strike(part,def,point,radius,dose,thermal,false);
}
bool cut_fusion_structure(Json& part,const Json& def,Vec2d point,double radius){
    return strike(part,def,point,radius,1.,false,true);
}
std::vector<FusionRings> fusion_islands(const Json& part,const Json& def){
    auto rings=fusion_remaining(part,def);
    const size_t count=rings.size();
    std::vector<size_t> parent(count);std::iota(parent.begin(),parent.end(),size_t(0));
    auto root=[&](size_t i){
        while(i!=parent[i]){parent[i]=parent[parent[i]];i=parent[i];}
        return i;
    };
    for_each_weld(rings,def,[&](size_t i,size_t j){parent[root(i)]=root(j);});
    struct Island {double area=0.;FusionRings rings;};
    std::vector<Island> islands;
    std::vector<size_t> index(count,count);
    for(size_t i=0;i<count;++i){
        auto& group=index[root(i)];
        if(group==count){group=islands.size();islands.emplace_back();}
        islands[group].area+=area(rings[i]);
        islands[group].rings.push_back(std::move(rings[i]));
    }
    std::stable_sort(islands.begin(),islands.end(),[](const Island& a,const Island& b){return a.area>b.area;});
    std::vector<FusionRings> result;
    for(auto& group:islands)result.push_back(std::move(group.rings));
    return result;
}
FusionMass fusion_structure_mass(const Json& part,const Json& def){
    const auto& source=stock(def);
    const auto mass=number(def,"fusionStockMassKg",number(def,"coreDryMassKg",number(def,"dryMassKg")));
    const auto density=mass/source.area;
    FusionMass result;
    // Triangle fan about a vertex, avoiding cancellation for small fragments
    // far from the original pivot. Integrate about that pivot, not the COM.
    const auto it=part.find("cppFusionRings");
    FusionRings damaged;
    const bool modular=part.contains("cppFusionModules");
    if(modular)damaged=fusion_remaining(part,def);
    else if(it!=part.end())damaged=unpack(*it);
    const auto& cells=!modular&&it==part.end()?source.cells:damaged;
    for(const auto& p:cells){
        const auto a=p[0];
        for(size_t i=2;i<p.size();++i){
            const auto b=p[i-1],c=p[i];
            const double dm=.5*det(b-a,c-a)*density;
            result.mass+=dm;
            result.moment_x+=dm*(a.x+b.x+c.x)/3.;
            result.moment_y+=dm*(a.y+b.y+c.y)/3.;
            result.inertia+=dm*(a.dot(a)+b.dot(b)+c.dot(c)+a.dot(b)+b.dot(c)+c.dot(a))/6.;
        }
    }
    return result;
}
void validate_fusion_structure(const Json& part,const Json& base){
    if(part.contains("cppFusionSplitPending")&&!part.at("cppFusionSplitPending").is_boolean())invalid();
    const bool modular=part.contains("cppFusionModules");
    if(auto wear=part.find("cppFusionWear");wear!=part.end()){
        const auto count=layout(base).faces.size();
        if(!wear->is_object()||wear->size()>count||(!modular&&!part.contains("cppFusionRings")))invalid();
        for(auto it=wear->begin();it!=wear->end();++it){
            const auto& key=it.key();
            if(key.empty()||key.size()>4||key.find_first_not_of("0123456789")!=std::string::npos)invalid();
            const size_t i=std::stoul(key);
            if(i>=count||std::to_string(i)!=key||!it->is_number()||!(it->get<double>()>=0.&&it->get<double>()<1.))invalid();
            if(modular&&checked_mask(part.at("cppFusionModules"),layout(base))[i]!='1')invalid();
        }
    }
    if(modular){
        const auto& l=layout(base);
        const auto& mask=checked_mask(part.at("cppFusionModules"),l);
        if(part.contains("cppFusionRings"))invalid();
        if(auto e=part.find("cppFusionEjecta");e!=part.end()){
            if(!flag(part,"cppFusionSplitPending"))invalid();
            const auto& lost=checked_mask(*e,l);
            for(size_t i=0;i<mask.size();++i)if(mask[i]=='1'&&lost[i]=='1')invalid();
        }
        return;
    }
    if(auto e=part.find("cppFusionEjecta");e!=part.end()){
        if(!flag(part,"cppFusionSplitPending")||!e->is_array())invalid();
        unpack(*e);
    }
    if(!part.contains("cppFusionRings")){
        if(flag(part,"cppFusionSplitPending"))invalid();
        return;
    }
    const auto& source=stock(base);
    const auto rings=unpack(part.at("cppFusionRings"));
    std::vector<Bounds> boxes;
    for(size_t i=0;i<rings.size();++i){
        const auto& p=rings[i];
        for(auto q:p)if(!std::isfinite(q.x)||!std::isfinite(q.y)||std::abs(q.x)>.5*source.w+eps||
                       std::abs(q.y)>.5*source.h+eps)invalid();
        if(area(p)<min_area)invalid();
        // Strictly positive turns and a single revolution reject reversals
        // and self-crossings, including multiply wrapped convex contours.
        Vec2d a=p.back();
        double turn=0.;
        for(size_t j=0;j<p.size();++j){
            const auto b=p[j],c=p[(j+1)%p.size()];
            const auto e=b-a,f=c-b;
            if(e.length()<=eps||det(e,f)<=0.)invalid();
            turn+=std::atan2(det(e,f),e.dot(f));
            a=b;
        }
        if(std::abs(turn-2.*PI)>1.e-6)invalid();
        boxes.emplace_back(p);
        for(size_t j=0;j<i;++j)if(boxes[i].meets(boxes[j])){
            FusionRings ignored;
            if(subtract(p,rings[j],boxes[j],ignored))invalid();
        }
        // A saved cell must be cut from this engine's original silhouette.
        FusionRings outside{p};
        for(const auto& original:source.cells){
            if(outside.empty())break;
            const Bounds box(original);
            if(!box.meets(boxes[i]))continue;
            FusionRings next;
            for(const auto& piece:outside)subtract(piece,original,box,next);
            if(next.size()>max_cells)invalid();
            outside.swap(next);
        }
        if(projected(outside)>1.e-7)invalid();
    }
}
}
