#include "truss_connectivity.hpp"
#include <numeric>

namespace moonflight {
namespace {
// Coincidence of the modelled joint centres, in metres. A tolerance based
// on beam thickness would connect overlapping silhouettes across a cut.
constexpr double joint_epsilon=1.e-8;
bool carrier(const TrussSpan& span){
    return span.geometry.role!=TrussRole::Stay && span.geometry.role!=TrussRole::Brace;
}

bool contains_joint(const TrussBeam& beam,Vec2d p){
    const auto v=beam.b-beam.a;
    const double vv=v.dot(v);
    if(vv<=0.)return false;
    const double t=std::clamp((p-beam.a).dot(v)/vv,0.,1.);
    return (beam.a+v*t-p).length()<=joint_epsilon;
}

bool anchored(const TrussSpan& diagonal,const TrussBeam& support){
    // Neither a new cut face nor a crossing at the middle of an X is a weld.
    return (diagonal.from==0. && contains_joint(support,diagonal.geometry.a)) ||
           (diagonal.to==1. && contains_joint(support,diagonal.geometry.b));
}

bool joined(const TrussSpan& one,const TrussSpan& two){
    if(one.beam==two.beam)return false;
    if(!carrier(one))return carrier(two)&&anchored(one,two.geometry);
    if(!carrier(two))return anchored(two,one.geometry);
    // In the giant and reducer layouts a post meets each longitudinal chord
    // at a station. Both members may continue right through that station.
    auto cross=[](Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;};
    const auto& a=one.geometry;
    const auto& b=two.geometry;
    const auto u=a.b-a.a,v=b.b-b.a;
    const double det=cross(u,v);
    if(std::abs(det)<1.e-16)return false;
    const auto p=a.a+u*(cross(b.a-a.a,v)/det);
    return contains_joint(a,p)&&contains_joint(b,p);
}
}

std::vector<TrussIsland> truss_islands(const Json& part,double w,double h){
    const auto spans=truss_active_spans(part,w,h);
    const size_t count=spans.size();
    std::vector<size_t> parent(count);
    std::iota(parent.begin(),parent.end(),size_t{0});
    auto root=[&](size_t i){
        while(i!=parent[i]){
            parent[i]=parent[parent[i]];
            i=parent[i];
        }
        return i;
    };
    const auto kind=truss_kind(part);
    if(kind==TrussKind::Giant||kind==TrussKind::Adapter){
        for(size_t i=0;i<count;++i){
            if(spans[i].geometry.role==TrussRole::Stay)continue;
            for(size_t j=0;j<i;++j){
                if(spans[j].geometry.role==TrussRole::Stay)continue;
                if(joined(spans[i],spans[j]))parent[root(i)]=root(j);
            }
        }
        // A tension stay follows a surviving anchorage. It cannot weld two
        // otherwise independent rigid bodies together, or duplicate its mass.
        for(size_t i=0;i<count;++i){
            if(spans[i].geometry.role!=TrussRole::Stay)continue;
            for(size_t j=0;j<count;++j){
                if(carrier(spans[j])&&anchored(spans[i],spans[j].geometry)){
                    parent[i]=root(j);
                    break;
                }
            }
        }
    }else{
        // Unsectioned legacy tubes and girders use flush collars.
        std::fill(parent.begin(),parent.end(),0);
    }
    std::vector<TrussIsland> result;
    std::vector<size_t> index(count,count);
    for(size_t i=0;i<count;++i){
        auto& k=index[root(i)];
        if(k==count){
            k=result.size();
            result.emplace_back();
        }
        auto& island=result[k];
        const auto& beam=spans[i].geometry;
        const double area=(beam.b-beam.a).length()*beam.width;
        island.spans.push_back(spans[i]);
        island.center=island.center+(beam.a+beam.b)*(.5*area);
        island.area+=area;
    }
    for(auto& island:result)if(island.area>0.)island.center=island.center/island.area;
    std::stable_sort(result.begin(),result.end(),[](const auto& a,const auto& b){return a.area>b.area;});
    return result;
}

Json truss_spans_json(const TrussIsland& island){
    Json records=Json::array();
    for(const auto& span:island.spans)
        records.push_back({{"beam",span.beam},{"from",span.from},{"to",span.to}});
    return records;
}
}
