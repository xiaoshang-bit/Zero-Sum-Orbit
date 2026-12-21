#include "truss_connectivity.hpp"
#include <stdexcept>
#include <type_traits>

namespace moonflight {
namespace {
struct Transition {std::string_view id;double outlet;int bays;};
constexpr Transition bridges[]={
    {"structural-adapter-bronto-titan",76.*256./726.,4},
    {"structural-adapter-bronto-pinch",84.*19.25/91.,5},
    {"structural-adapter-titan-pinch",84.*19.25/91.,3},
    {"structural-adapter-l-m",2.,2},
    {"structural-adapter-l-s",1.,3},
    {"structural-adapter-m-s",1.,1},
};
const Transition* transition(std::string_view id){
    for(const auto& b:bridges)if(id==b.id)return &b;
    return nullptr;
}
}
double truss_narrow_span(const Json& part){
    const auto* b=transition(text(part,"typeId"));
    return b?b->outlet:6.;
}
TrussKind truss_kind(const Json& part) {
    const auto it = part.find("typeId");
    if (it == part.end() || !it->is_string()) return TrussKind::None;
    // The medium size keeps the unsuffixed blueprint id. Dimensions come from
    // the catalogue, including for the three-bay girder (xl-s, xl, xl-l).
    std::string_view id = it->get_ref<const std::string&>();
    if (id=="structural-giant-pinch" || id=="structural-giant-titan" || id=="structural-giant-bronto")
        return TrussKind::Giant;
    if (transition(id) || id=="structural-adapter-pinch" || id=="structural-adapter-titan" || id=="structural-adapter-bronto")
        return TrussKind::Adapter;
    if (id.size() >= 2 && (id.substr(id.size()-2) == "-s" || id.substr(id.size()-2) == "-l"))
        id.remove_suffix(2);
    if (id == "structural-tube-frame") return TrussKind::Tube;
    if (id == "structural-square-truss") return TrussKind::Square;
    if (id == "structural-steel-girder") return TrussKind::Girder;
    if (id == "structural-steel-girder-xl") return TrussKind::LongGirder;
    return TrussKind::None;
}

std::vector<TrussBeam> intact_truss_beams(const Json& part, double w, double h) {
    std::vector<TrussBeam> beams;
    const double x = w * .5, y = h * .5;
    const auto vertical = [&](double cx, double edge, double diameter, TrussRole role) {
        beams.push_back({{cx,-edge},{cx,edge},diameter,role});
    };
    const auto horizontal = [&](double cy, double edge, double diameter, TrussRole role) {
        beams.push_back({{-edge,cy},{edge,cy},diameter,role});
    };
    const auto kind = truss_kind(part);
    if (kind == TrussKind::Giant || kind == TrussKind::Adapter) {
        // Both flanges are planar. Small bridges continue the open X web
        // and double channels of a horizontal modular girder.
        const auto* bridge=transition(text(part,"typeId"));
        if(bridge&&h<=4.){
            const double rail=h*.065,flange=h*.0875,tip=bridge->outlet*.5;
            const double left=-x+flange*.5;
            auto node=[&](int i,double sign){
                const double t=double(i)/bridge->bays;
                return Vec2d{left+t*(w-flange),sign*(y+t*(tip-y)-rail*.5)};
            };
            for(double sign:{-1.,1.}){
                for(int i=0;i<bridge->bays;++i)
                    beams.push_back({node(i,sign),node(i+1,-sign),rail*.35,TrussRole::Brace});
                beams.push_back({node(0,sign),node(bridge->bays,sign),rail,TrussRole::Rail});
            }
            for(int i=0;i<=bridge->bays;++i){
                auto v=node(i,1.);
                bool end=i==0||i==bridge->bays;
                vertical(v.x,v.y+rail*.5,end?flange:rail,end?TrussRole::Socket:TrussRole::Crossbar);
            }
            return beams;
        }
        const bool reducer = kind == TrussKind::Adapter;
        const auto id=text(part,"typeId");
        const bool titan=id.find("-titan")!=std::string::npos;
        const bool bronto=id.find("-bronto")!=std::string::npos;
        const int bays=bridge?bridge->bays:bronto?(reducer?4:6):titan?(reducer?3:4):(reducer?2:3);
        const int decks=bronto?3:titan?2:1;
        // Retain the original mounting envelope. Distribute the existing
        // steel budget over the chords, shorter panels and tension stays.
        const double rail=bronto?1.06:titan?.72:.55;
        const double face=rail*1.55;
        auto station=[&](int i){return -x+face*.5+(w-face)*i/bays;};
        const double outlet=bridge?bridge->outlet*.5:3.;
        auto extent=[&](int i){return reducer?y+(outlet-y)*i/bays:y;};
        auto node=[&](int i,int deck,double side){
            return Vec2d{station(i),side*(extent(i)-.5*rail)*deck/decks};
        };
        for(double side:{-1.,1.}){
            // On a bridge, run the intermediate chords all the way to
            // the second truss. Only 6 m terminal adapters use a fan.
            const bool fan=reducer&&!bridge;
            const int end=fan?bays-1:bays;
            for(int j=1;j<decks;++j)
                beams.push_back({node(0,j,side),node(end,j,side),rail*.52,TrussRole::Stringer});
            for(int i=0;i<bays;++i){
                if(fan&&i==end){
                    for(int j=0;j<decks;++j)
                        beams.push_back({node(i,j,side),node(bays,j==0?decks:0,side),
                                         rail*(j==0?.115:.37),j==0?TrussRole::Stay:TrussRole::Brace});
                    if(decks==1)beams.push_back({node(i,1,side),node(bays,0,side),rail*.46,TrussRole::Brace});
                    continue;
                }
                for(int j=0;j<decks;++j){
                    // Single crossed bay, double K web, or three decks with
                    // opposing diagonals. Stay anchors occupy the other corners.
                    const bool rise=bronto?((i<bays/2)!=(j==1)):((i+j)%2!=0);
                    const int lo=rise?i:i+1,hi=rise?i+1:i;
                    beams.push_back({node(lo,j,side),node(hi,j+1,side),rail*(bronto?.32:.425),TrussRole::Brace});
                    if(!bronto||j!=1)
                        beams.push_back({node(hi,j,side),node(lo,j+1,side),rail*(bronto?.068:.092),TrussRole::Stay});
                }
            }
            // Short haunches transfer each outside chord into its post.
            for(int i=0;i<=bays;++i){
                auto top=node(i,decks,side);
                for(int step:{-1,1}){
                    if(i+step<0||i+step>bays)continue;
                    auto along=node(i+step,decks,side)-top;
                    const auto reach=std::min(2.15*rail,extent(i)*.29);
                    if(reach<1.36*rail)continue;
                    beams.push_back({top-Vec2d{0,side*reach},top+along*(reach*1.27/along.length()),
                                     .38*rail,TrussRole::Brace});
                }
            }
            beams.push_back({node(0,decks,side),node(bays,decks,side),rail,TrussRole::Rail});
        }
        for(int i=0;i<=bays;++i){
            const bool seat=i==0||i==bays;
            vertical(station(i),extent(i),seat?face:rail*.79,seat?TrussRole::Socket:TrussRole::Crossbar);
        }
        beams.push_back({{-x,0.},{x,0.},rail*2.48,TrussRole::Spine});
    } else if (kind == TrussKind::Tube) {
        // The four long rails divide the width 1:2:1. End collars project
        // beyond the crossbars, so a flush attachment meets each collar first.
        const double rail = w * .026, bar = h * .018, seat = h * .014;
        const double outer = x - rail * .5, end = y - seat - bar * .5;
        for (double cx : {-outer,-outer*.5,outer*.5,outer})
            vertical(cx,end,rail,TrussRole::Rail);
        for (double cy : {-end,-h*.212,h*.212,end})
            horizontal(cy,x,bar,TrussRole::Crossbar);
        for (double side : {-1.,1.})
            horizontal(side*(y-seat*.5),w*.09,seat,TrussRole::Socket);
    } else if (kind != TrussKind::None) {
        // Top-down view of the steel box girder. End plates are flush, so a
        // chain of three short modules has the same pitch as the long girder.
        const int bays = kind == TrussKind::LongGirder ? 3 : 1;
        const double side = w*.070, end = w*.095, stay = w*.021;
        const double dx = x - side*.5;
        const auto station = [&](int i) {
            if (i==0) return -y+end*.5;
            if (i==bays) return y-end*.5;
            return -y+i*(h/bays);
        };
        for (int i=0; i<bays; ++i) {
            for (double sign : {-1.,1.})
                beams.push_back({{-dx*sign,station(i)},{dx*sign,station(i+1)},stay,TrussRole::Brace});
        }
        for (double sign : {-1.,1.})
            vertical(sign*dx,y-end,side,TrussRole::Rail);
        for (int i=0; i<=bays; ++i)
            horizontal(station(i),x,(i==0 || i==bays)?end:side,TrussRole::Crossbar);
    }
    return beams;
}

namespace {
constexpr size_t max_cuts=128;
constexpr double minimum_hit=.002; // Cosmetic grazes must not sever a member.
constexpr double minimum_span=1.e-6;
struct Cut {size_t beam;double from,to;};

bool supports_cuts(const Json& part) {
    const auto kind=truss_kind(part);
    return (kind==TrussKind::Giant || kind==TrussKind::Adapter) && !flag(part,"cppFragment");
}

std::vector<Cut> read_intervals(const Json& records,size_t count,bool ownership=false) {
    const double inset=ownership?0.:minimum_span;
    if(!records.is_array() || records.size()>max_cuts+(ownership?count:0) || (ownership&&records.empty()))
        throw std::invalid_argument("Invalid truss member intervals");
    std::vector<Cut> cuts;
    cuts.reserve(records.size());
    for(const auto& record:records){
        const double i=number(record,"beam",-1),from=number(record,"from",-1),to=number(record,"to",-1);
        if(!(i>=0 && i<count && i==std::floor(i) &&
             from>=inset && to<=1.-inset && to-from>=minimum_span))
            throw std::invalid_argument("Invalid truss member interval");
        cuts.push_back({size_t(i),from,to});
    }
    std::sort(cuts.begin(),cuts.end(),[](const Cut& a,const Cut& b){
        return a.beam!=b.beam ? a.beam<b.beam : a.from<b.from;
    });
    for(size_t i=1;i<cuts.size();++i)
        if(cuts[i].beam==cuts[i-1].beam && cuts[i].from-cuts[i-1].to<minimum_span)
            throw std::invalid_argument("Overlapping truss member intervals");
    return cuts;
}

// Keep persistent indices relative to the original mesh. A second hit on a
// surviving stub cannot renumber the other braces or reopen an earlier gap.
template<class Visit>
void visit_spans(const Json& part,const std::vector<TrussBeam>& original,const std::vector<Cut>& cuts,Visit visit) {
    size_t next=0;
    // Ownership can already end at a cut face. Subtracting the complete history
    // again must leave the interval unchanged, even after a second split.
    auto emit=[&](size_t i,double start,double end){
        while(next<cuts.size() && (cuts[next].beam<i || (cuts[next].beam==i && cuts[next].to<=start)))++next;
        for(size_t j=next;j<cuts.size() && cuts[j].beam==i && cuts[j].from<end;++j){
            if(cuts[j].from>start)visit(i,original[i],start,cuts[j].from);
            start=std::max(start,cuts[j].to);
        }
        if(start<end)visit(i,original[i],start,end);
    };
    const auto owned=part.find("cppTrussSpans");
    if(owned==part.end()){
        for(size_t i=0;i<original.size();++i)emit(i,0.,1.);
    }else{
        for(const auto& span:read_intervals(*owned,original.size(),true))emit(span.beam,span.from,span.to);
    }
}

std::vector<Cut> read_cuts(const Json& part,size_t count) {
    const auto it=part.find("cppTrussDamage");
    return it==part.end()?std::vector<Cut>{}:read_intervals(*it,count);
}

template<class Span>
std::vector<Span> remaining_beams(const Json& part,const std::vector<TrussBeam>& original) {
    auto cuts=read_cuts(part,original.size());
    std::vector<Span> result;
    result.reserve(original.size()+cuts.size());
    visit_spans(part,original,cuts,[&](size_t i,const TrussBeam& beam,double from,double to){
        const auto axis=beam.b-beam.a;
        const TrussBeam geometry{from==0.?beam.a:beam.a+axis*from,to==1.?beam.b:beam.a+axis*to,beam.width,beam.role};
        if constexpr(std::is_same_v<Span,TrussBeam>)result.push_back(geometry);
        else result.push_back({i,from,to,geometry});
    });
    return result;
}
}

std::vector<TrussSpan> truss_active_spans(const Json& part,double w,double h) {
    return remaining_beams<TrussSpan>(part,intact_truss_beams(part,w,h));
}

void validate_truss_damage(const Json& part,double w,double h) {
    if(!part.contains("cppTrussDamage")&&!part.contains("cppTrussSpans"))return;
    if(!supports_cuts(part))throw std::invalid_argument("Unexpected truss member damage");
    if(!part.contains("cppTrussSpans")){
        read_cuts(part,intact_truss_beams(part,w,h).size());
        return;
    }
    auto spans=truss_active_spans(part,w,h);
    if(spans.empty()||std::any_of(spans.begin(),spans.end(),[](const auto& s){return s.to-s.from<minimum_span;}))
        throw std::invalid_argument("Invalid remaining truss span");
}

bool damage_truss_member(Json& part,double w,double h,Vec2d point,double loss_fraction,
                         Vec2d travel,double tolerance) {
    if(!std::isfinite(loss_fraction) || loss_fraction<minimum_hit || !std::isfinite(point.x) ||
       !std::isfinite(point.y) || !supports_cuts(part))return false;
    const auto original=intact_truss_beams(part,w,h);
    const auto cuts=read_cuts(part,original.size());
    if(cuts.size()>=max_cuts)return false;
    const double speed=travel.length();
    const bool through=std::isfinite(speed)&&speed>1.e-9;
    if(through)travel=travel/speed;
    struct Span {size_t beam; double start,end,t,entry;};
    Span contact{original.size()};
    std::vector<Span> following;
    double closest=INFINITY;
    // A frame is one gameplay part. Resolve a confirmed through event on its
    // remaining strips before the part is retired from this event. Never extend
    // a point hit or infer a path from the bounding rectangle alone.
    visit_spans(part,original,cuts,[&](size_t i,const TrussBeam& beam,double start,double end){
        const auto axis=beam.b-beam.a;
        const double length=axis.length();
        if(length<=0. || end-start<10.*minimum_span)return;
        const auto u=axis/length,v=Vec2d{-u.y,u.x},offset=point-beam.a;
        const double x=offset.dot(u),y=offset.dot(v),r=.5*beam.width;
        const double dx=x-std::clamp(x,start*length,end*length);
        const double gap=std::hypot(dx,std::max(0.,std::abs(y)-r));
        if(gap<=tolerance+1.e-8){
            const double score=gap*1.e4+std::abs(y);
            if(score<=closest){
                contact={i,start,end,std::clamp(x/length,start,end),0.};
                closest=score;
            }
        }
        if(!through||gap<=1.e-8)return;
        double enter=0.,leave=INFINITY;
        auto interval=[&](double value,double step,double lo,double hi){
            if(std::abs(step)<1.e-10)return value>lo&&value<hi;
            double a=(lo-value)/step,b=(hi-value)/step;
            if(a>b)std::swap(a,b);
            enter=std::max(enter,a);leave=std::min(leave,b);
            return enter+1.e-8<leave;
        };
        if(interval(x,travel.dot(u),start*length,end*length)&&interval(y,travel.dot(v),-r,r))
            following.push_back({i,start,end,(x+.5*(enter+leave)*travel.dot(u))/length,enter});
    });
    if(contact.beam==original.size())return false;
    std::stable_sort(following.begin(),following.end(),[](auto a,auto b){return a.entry<b.entry;});
    const double strength=std::sqrt(std::min(1.,loss_fraction));
    auto append=[&](const Span& s){
        const auto& beam=original[s.beam];
        const double length=(beam.b-beam.a).length(),span=s.end-s.start;
        const double stub=std::min(span*.15,std::max(2.*minimum_span,.25*beam.width/length));
        const double gap=std::min(span*.4,(1.35+4.*strength)*beam.width/length+.0075+.025*strength);
        const double from=std::clamp(s.t-.5*gap,s.start+stub,s.end-stub-gap);
        part["cppTrussDamage"].push_back({{"beam",s.beam},{"from",from},{"to",from+gap}});
    };
    append(contact);
    for(const auto& span:following){
        if(part.at("cppTrussDamage").size()>=max_cuts)break;
        if(span.beam==contact.beam||span.entry<=tolerance+1.e-8)continue;
        append(span);
    }
    return true;
}

std::vector<TrussBeam> truss_beams(const Json& part,double w,double h) {
    auto original=intact_truss_beams(part,w,h);
    if((!part.contains("cppTrussDamage")&&!part.contains("cppTrussSpans")) || !supports_cuts(part))return original;
    return remaining_beams<TrussBeam>(part,original);
}

std::vector<std::vector<Vec2d>> truss_polygons(const Json& part, double w, double h) {
    std::vector<std::vector<Vec2d>> result;
    for (const auto& beam : truss_beams(part,w,h)) {
        const auto axis = beam.b - beam.a;
        const auto n = Vec2d{-axis.y,axis.x} * (.5*beam.width/axis.length());
        result.push_back({beam.a-n,beam.b-n,beam.b+n,beam.a+n});
    }
    return result;
}

TrussMass truss_mass(const Json& part, double w, double h, double mass) {
    // Uniform wall gauge. Use the original steel density after each cut,
    // so the weight of the missing interval is not spread over its neighbours.
    auto beams=intact_truss_beams(part,w,h);
    double original_area=0.;
    if((part.contains("cppTrussDamage")||part.contains("cppTrussSpans")) && supports_cuts(part)){
        for(const auto& beam:beams)original_area+=(beam.b-beam.a).length()*beam.width;
        beams=remaining_beams<TrussBeam>(part,beams);
    }
    double area = 0, moment = 0, first = 0, first_y = 0;
    for (const auto& beam : beams) {
        const auto mid = (beam.a + beam.b) * .5;
        const double length = (beam.b-beam.a).length(), weight = length * beam.width;
        area += weight;
        first += weight * mid.x;
        first_y += weight * mid.y;
        moment += weight * (mid.dot(mid) + (length*length + beam.width*beam.width)/12.);
    }
    const double total=original_area>0.?original_area:area;
    return total>0.?TrussMass{mass*moment/total,mass*first/total,mass*first_y/total,
                              original_area>0.?mass*area/total:mass}:TrussMass{};
}
}
