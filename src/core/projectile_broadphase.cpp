#include "projectile_broadphase.hpp"
#include <limits>
namespace moonflight {
namespace {
bool finite_state(const State& s){return std::isfinite(s.x)&&std::isfinite(s.y)&&std::isfinite(s.vx)&&std::isfinite(s.vy)&&std::isfinite(s.theta)&&std::isfinite(s.omega)&&std::isfinite(s.t);}
double lower(double value){return std::nextafter(std::nextafter(value,-INFINITY),-INFINITY);}
double upper(double value){return std::nextafter(std::nextafter(value,INFINITY),INFINITY);}
}
ProjectileBroadphase::Node ProjectileBroadphase::body_node(size_t index,const ProjectileBroadphaseBody& body)const{
    Node node;node.body=index;if(!body.active)return node;
    if(!valid_domain_||!finite_state(body.state)||!std::isfinite(body.radius_m)){node.invalid=true;return node;}
    const auto& s=body.state;const double begin=min_time_-s.t,end=max_time_-s.t;
    // Match linear_state_at's operation order. Rotation preserves distance to
    // the COM, so even a many-turn spinner stays inside this complete sphere.
    double x0=s.x+s.vx*begin,y0=s.y+s.vy*begin,x1=s.x+s.vx*end,y1=s.y+s.vy*end;
    node.max_radius_m=3*std::max(0.,body.radius_m);double pad=(node.max_radius_m+.002)/1000;
    node.box={lower(std::min(x0,x1)-pad),lower(std::min(y0,y1)-pad),upper(std::max(x0,x1)+pad),upper(std::max(y0,y1)+pad),false};
    const auto& b=node.box;if(!std::isfinite(b.x0)||!std::isfinite(b.y0)||!std::isfinite(b.x1)||!std::isfinite(b.y1)||!std::isfinite(node.max_radius_m)){node.invalid=true;node.box.empty=true;}
    return node;
}
ProjectileBroadphase::ProjectileBroadphase(const std::vector<ProjectileBroadphaseBody>& bodies,double min_time,double max_time):min_time_(min_time),max_time_(max_time){
    valid_domain_=std::isfinite(min_time_)&&std::isfinite(max_time_)&&min_time_<=max_time_;
    leaves_.resize(bodies.size(),-1);nodes_.reserve(bodies.empty()?0:bodies.size()*2-1);stack_.reserve(64);
    std::vector<Node> entries;entries.reserve(bodies.size());std::vector<size_t> order;order.reserve(bodies.size());
    for(size_t index=0;index<bodies.size();++index){entries.push_back(body_node(index,bodies[index]));invalid_bodies_+=entries.back().invalid;order.push_back(index);}
    if(!order.empty())root_=build(order,0,order.size(),-1,entries);
}
int ProjectileBroadphase::build(std::vector<size_t>& order,size_t begin,size_t end,int parent,const std::vector<Node>& entries){
    int index=static_cast<int>(nodes_.size());nodes_.push_back({});nodes_[index].parent=parent;
    if(end-begin==1){nodes_[index]=entries[order[begin]];nodes_[index].parent=parent;leaves_[order[begin]]=index;return index;}
    Box span;for(size_t i=begin;i<end;++i){const auto& b=entries[order[i]].box;if(b.empty)continue;if(span.empty)span=b;else{span.x0=std::min(span.x0,b.x0);span.y0=std::min(span.y0,b.y0);span.x1=std::max(span.x1,b.x1);span.y1=std::max(span.y1,b.y1);}}
    bool vertical=!span.empty&&(span.y1-span.y0>span.x1-span.x0);
    std::stable_sort(order.begin()+begin,order.begin()+end,[&](size_t a,size_t b){const auto& aa=entries[a].box;const auto& bb=entries[b].box;double ca=aa.empty?0:vertical?aa.y0*.5+aa.y1*.5:aa.x0*.5+aa.x1*.5,cb=bb.empty?0:vertical?bb.y0*.5+bb.y1*.5:bb.x0*.5+bb.x1*.5;return ca<cb||(ca==cb&&a<b);});
    size_t middle=begin+(end-begin)/2;int left=build(order,begin,middle,index,entries),right=build(order,middle,end,index,entries);nodes_[index].left=left;nodes_[index].right=right;merge(index);return index;
}
void ProjectileBroadphase::merge(int index){
    auto& node=nodes_[index];const auto& a=nodes_[node.left];const auto& b=nodes_[node.right];node.max_radius_m=std::max(a.max_radius_m,b.max_radius_m);node.invalid=a.invalid||b.invalid;
    if(a.box.empty)node.box=b.box;else if(b.box.empty)node.box=a.box;else node.box={std::min(a.box.x0,b.box.x0),std::min(a.box.y0,b.box.y0),std::max(a.box.x1,b.box.x1),std::max(a.box.y1,b.box.y1),false};
}
void ProjectileBroadphase::refit(size_t original_index,const ProjectileBroadphaseBody& body){
    ++stats_.refits;if(original_index>=leaves_.size()){valid_domain_=false;return;}int index=leaves_[original_index];auto replacement=body_node(original_index,body);invalid_bodies_-=nodes_[index].invalid;invalid_bodies_+=replacement.invalid;replacement.parent=nodes_[index].parent;nodes_[index]=std::move(replacement);
    for(int parent=nodes_[index].parent;parent>=0;parent=nodes_[parent].parent)merge(parent);
}
bool ProjectileBroadphase::query(const State& from,const State& to,double radius_m,std::vector<size_t>& output)const{
    ++stats_.queries;output.clear();auto fallback=[&](){++stats_.fallbacks;output.clear();return false;};
    if(!valid_domain_||invalid_bodies_||!finite_state(from)||!finite_state(to)||!std::isfinite(radius_m)||from.t>to.t||from.t<min_time_||to.t>max_time_)return fallback();
    if(root_<0||nodes_[root_].box.empty)return true;const auto& root=nodes_[root_];const auto& b=root.box;
    double p_abs=std::abs(from.x)+std::abs(from.y)+std::abs(to.x)+std::abs(to.y),body_abs=std::max(std::abs(b.x0),std::abs(b.x1))+std::max(std::abs(b.y0),std::abs(b.y1)),radius=std::max(0.,radius_m);
    // The legacy radial code squares relative metre coordinates. At extreme
    // finite magnitudes those squares can overflow and its NaN comparison may
    // accept anything. Do not replace that exceptional path with a rejection.
    if(p_abs+2*body_abs>std::sqrt(std::numeric_limits<double>::max())/8000)return fallback();
    // Superset of the radial check's 32*eps*(L1(q0)+L1(q1)+3R+r+.002+1).
    // L1 and the entire tree envelope bound every body's two relative sums;
    // the additional factor covers outward arithmetic, including far origins.
    double rounding=64*std::numeric_limits<double>::epsilon()*(p_abs+2*body_abs+(root.max_radius_m+radius+.002+1)/1000),pad=radius/1000+rounding;
    Box query_box{lower(std::min(from.x,to.x)-pad),lower(std::min(from.y,to.y)-pad),upper(std::max(from.x,to.x)+pad),upper(std::max(from.y,to.y)+pad),false};
    if(!std::isfinite(query_box.x0)||!std::isfinite(query_box.y0)||!std::isfinite(query_box.x1)||!std::isfinite(query_box.y1))return fallback();
    stack_.clear();stack_.push_back(root_);while(!stack_.empty()){int index=stack_.back();stack_.pop_back();const auto& node=nodes_[index];++stats_.node_tests;const auto& box=node.box;if(box.empty||query_box.x1<box.x0||box.x1<query_box.x0||query_box.y1<box.y0||box.y1<query_box.y0)continue;if(node.left<0)output.push_back(node.body);else{stack_.push_back(node.right);stack_.push_back(node.left);}}
    std::sort(output.begin(),output.end());stats_.body_candidates+=output.size();return true;
}
}
