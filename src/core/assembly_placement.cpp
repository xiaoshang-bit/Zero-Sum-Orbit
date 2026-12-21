#include "assembly_placement.hpp"
#include "part_limits.hpp"
#include "armor_frame.hpp"
#include "ciws_geometry.hpp"
#include "truss_geometry.hpp"
#include <set>
#include <limits>
namespace moonflight {
namespace {
constexpr double max_truss_snap_scale=7.;
bool release_ring(const Json& part){
    const auto it=part.find("typeId");
    if(it==part.end()||!it->is_string())return false;
    const auto& id=it->get_ref<const std::string&>();
    return id.rfind("structural-decoupler-",0)==0||
           id.rfind("structural-radial-",0)==0;
}
bool modular_frame(const Json& part){return is_truss(part)||release_ring(part);}
bool large_truss(TrussKind kind){return kind==TrussKind::Giant||kind==TrussKind::Adapter;}
struct Edge{Vec2d a,b,n,mid;double length;};
// The outermost plates carry loads. Internal ledges and lock posts must not attract parts.
bool release_edge(const Edge& edge,const Json& part,const Json& def){
    const bool radial=text(def,"separationMode")=="radial";
    const auto axis=rotate(radial?Vec2d{0.,1.}:Vec2d{1.,0.},number(part,"angle"));
    const auto offset=edge.mid-Vec2d{number(part,"x"),number(part,"y")};
    return std::abs(edge.n.dot(axis))>.999999 &&
           std::abs(std::abs(offset.dot(axis))-.5*number(def,radial?"height":"width"))<1e-6;
}
// Only the +X mounting plate can attract a frame, including in the ordinary
// surface pass when the pointer is off-centre. Ignore internal plates and lips.
bool fusion_mount_edge(const Edge& edge,const Json& engine,const Json& definition){
    const Vec2d origin{number(engine,"x"),number(engine,"y")};
    const Vec2d axis=rotate({1.,0.},number(engine,"angle"));
    return edge.n.dot(axis)>.999999 &&
           std::abs((edge.mid-origin).dot(axis)-number(definition,"width")*.5)<1e-6;
}
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
bool inside(const std::vector<Vec2d>& polygon,Vec2d point){bool positive=false,negative=false;for(size_t i=0;i<polygon.size();++i){double side=cross(polygon[(i+1)%polygon.size()]-polygon[i],point-polygon[i]);positive=positive||side>1e-9;negative=negative||side< -1e-9;}return polygon.size()>=3&&!(positive&&negative);}
std::vector<Edge> exposed_edges(const std::vector<std::vector<Vec2d>>& polygons,bool filter=true){std::vector<Edge> edges;for(size_t index=0;index<polygons.size();++index){const auto& ring=polygons[index];double area=0;for(size_t i=0;i<ring.size();++i)area+=cross(ring[i],ring[(i+1)%ring.size()]);for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()],delta=b-a;double length=delta.length();if(length<1e-8)continue;Vec2d n=area>=0?Vec2d{delta.y/length,-delta.x/length}:Vec2d{-delta.y/length,delta.x/length},mid=(a+b)/2;bool hidden=false;if(filter)for(size_t other=0;other<polygons.size();++other)if(other!=index&&inside(polygons[other],mid+n*1e-5)){hidden=true;break;}if(!hidden)edges.push_back({a,b,n,mid,length});}}return edges;}
std::vector<Edge> surface_edges(const Catalog& c,const Json& part){return exposed_edges(c.collision_polygons(part));}
std::pair<double,double> projection(const std::vector<Vec2d>& ring,Vec2d axis){std::pair<double,double> result{1e100,-1e100};for(auto q:ring){result.first=std::min(result.first,q.dot(axis));result.second=std::max(result.second,q.dot(axis));}return result;}
const Json* anchor_part(const Json& moving,const Json& candidate){for(const auto& p:moving)if(text(p,"id")==text(candidate,"id"))return &p;return nullptr;}
bool valid_group(const Catalog& c,const Json& moving,const Json& baseline,const Json& placement,const Json& fixed){auto positioned=placed_assembly_parts(moving,baseline,placement);for(const auto& p:positioned){if(std::abs(number(p,"x"))>MAX_BLUEPRINT_COORDINATE_M||std::abs(number(p,"y"))>MAX_BLUEPRINT_COORDINATE_M)return false;for(const auto& q:fixed)if(c.separation(p,q)< -1e-5)return false;}return true;}
Json pose(const Json& p){return {{"x",number(p,"x")},{"y",number(p,"y")},{"angle",number(p,"angle")}};}
Json part_at(const Json& part,const Json& placement){auto result=part;for(const char* key:{"x","y","angle"})if(placement.contains(key))result[key]=placement[key];return result;}

Json stationary_parts(const Json& moving,const Json& all){std::set<std::string> ids;for(const auto& p:moving)ids.insert(text(p,"id"));Json fixed=Json::array();for(const auto& p:all)if(!ids.count(text(p,"id")))fixed.push_back(p);return fixed;}
// Keep the normal contact correction and spend at most one extra attraction
// distance sliding along the surface. Nearly horizontal faces cannot be used
// to teleport to a distant intersection with the world centre line.
bool centerline_slide(const Catalog& c,Json& placed,Vec2d tangent,double distance){const double y=assembly_part_center(c,placed).y;if(std::abs(y)<=1e-8)return true;if(std::abs(tangent.y)<1e-8)return false;const double shift=-y/tangent.y;if(std::abs(shift)>distance+1e-8)return false;placed["x"]=number(placed,"x")+tangent.x*shift;placed["y"]=number(placed,"y")+tangent.y*shift;return true;}
Json corrected_surface(const Catalog& c,Json candidate,const Json& moving,const Json& baseline,const Json& fixed,double distance){
    double best=std::numeric_limits<double>::infinity();
    Vec2d shift;
    const auto own=c.collision_polygons(candidate);
    const bool fusion=c.definition(candidate).contains("fusionVariant");
    for(const auto& host:fixed){
        // A different root can also invoke this fallback. Its unrestricted
        // SAT correction must not pull a frame onto the exhaust end.
        if(fusion&&modular_frame(host))continue;
        if(!text(candidate,"tankGroupId").empty()&&text(candidate,"tankGroupId")==text(host,"tankGroupId"))continue;
        const auto other=c.collision_polygons(host);
        for(const auto& a:own)for(const auto& b:other)for(const auto* ring:{&a,&b})for(size_t i=0;i<ring->size();++i){
            auto e=(*ring)[(i+1)%ring->size()]-(*ring)[i];
            if(e.length()<1e-8)continue;
            Vec2d n{-e.y/e.length(),e.x/e.length()};
            auto x=projection(a,n),y=projection(b,n);
            for(double signed_distance:{y.first-x.second,y.second-x.first}){
                double length=std::abs(signed_distance);
                if(length>distance||length>=best)continue;
                auto shifted=candidate;
                shifted["x"]=number(candidate,"x")+signed_distance*n.x;
                shifted["y"]=number(candidate,"y")+signed_distance*n.y;
                if(std::abs(c.separation(shifted,host))>1e-5||!valid_group(c,moving,baseline,shifted,fixed))continue;
                best=length;shift=n*signed_distance;
            }
        }
    }
    candidate["x"]=number(candidate,"x")+shift.x;candidate["y"]=number(candidate,"y")+shift.y;
    return candidate;
}
}
Json AssemblyPlacementIndex::nearby(const Catalog& c,const Json& candidate,const Json& moving,const Json& all,const std::string& root_id,double distance)const{
    const bool compatible=catalog_==&c&&epoch_==c.definition_epoch()&&parts_.is_array()&&parts_.size()==all.size()&&bounds_.size()==all.size();
    auto envelope=[&](const Json& part){Bounds b{INFINITY,-INFINITY,INFINITY,-INFINITY};for(const auto& ring:c.collision_polygons(part))for(auto q:ring){b.left=std::min(b.left,q.x);b.right=std::max(b.right,q.x);b.bottom=std::min(b.bottom,q.y);b.top=std::max(b.top,q.y);}return b;};
    if(!compatible){
        std::vector<Bounds> next;next.reserve(all.size());
        for(const auto& part:all)next.push_back(envelope(part));
        parts_=all;bounds_=std::move(next);catalog_=&c;epoch_=c.definition_epoch();
    }else for(size_t i=0;i<all.size();++i)if(parts_[i]!=all[i]){bounds_[i]=envelope(all[i]);parts_[i]=all[i];}
    auto* anchor=anchor_part(moving,candidate);if(!anchor)return all;
    const auto before=assembly_part_center(c,*anchor),center=assembly_part_center(c,candidate);double radius=0;
    for(const auto& part:moving)for(const auto& ring:c.collision_polygons(part))for(auto q:ring)radius=std::max(radius,(q-before).length());
    // The broad phase must include the full translation of a large socket
    // even when another assembly member would collide only after the snap.
    const bool modular=modular_frame(candidate)||c.definition(candidate).contains("fusionVariant");
    radius+=(modular?max_truss_snap_scale:4.)*distance+.05;Json result=Json::array();
    for(size_t i=0;i<parts_.size();++i){const auto& b=bounds_[i];double dx=std::max({b.left-center.x,0.,center.x-b.right}),dy=std::max({b.bottom-center.y,0.,center.y-b.top});if(text(parts_[i],"id")==root_id||dx*dx+dy*dy<=radius*radius)result.push_back(parts_[i]);}
    return result;
}
Vec2d assembly_part_center(const Catalog& c,const Json& p){const auto& d=c.definition(p);const double mass=number(d,"dryMassKg")+number(p,"fuelKg");return Vec2d{number(p,"x"),number(p,"y")}+rotate({mass>0?number(d,"armorFirstMomentXKgM")/mass:0,number(d,"massCenterOffsetY",number(d,"centerOffsetY"))*(flag(p,"mirrored")?-1.:1.)},number(p,"angle"));}
bool assembly_part_contains(const Catalog& c,const Json& p,Vec2d point){for(const auto& ring:c.collision_polygons(p))if(inside(ring,point))return true;return false;}
Json placed_assembly_parts(const Json& moving,const Json& anchor,const Json& placement){
    Json result=Json::array();const double turn=wrap_angle(number(placement,"angle")-number(anchor,"angle"));const Vec2d from{number(anchor,"x"),number(anchor,"y")},to{number(placement,"x"),number(placement,"y")};
    for(auto p:moving){clear_automatic_armor_mounts(p);auto at=to+rotate(Vec2d{number(p,"x"),number(p,"y")}-from,turn);p["x"]=at.x;p["y"]=at.y;p["angle"]=wrap_angle(number(p,"angle")+turn);result.push_back(std::move(p));}return result;
}
namespace {

// Prefer matching the centre of a modular face to another face. Snapping
// to an arbitrary exposed beam first can leave the two collars off-centre.
Json truss_face_snap(const Catalog& c,const Json& candidate,const Json& moving,
                     const Json& baseline,const Json& fixed,double distance,bool centerline){
    const auto& d=c.definition(candidate);
    const auto kind=truss_kind(candidate);
    const bool engine=d.contains("fusionVariant");
    const Vec2d size{number(d,"width"),number(d,"height")};
    const Vec2d pointer{number(candidate,"x"),number(candidate,"y")};
    double best=std::numeric_limits<double>::infinity();
    Json result;
    for(const auto& host:fixed){
        const auto host_kind=truss_kind(host);
        if(engine&&host_kind==TrussKind::None&&!release_ring(host))continue;
        const auto& hd=c.definition(host);
        const bool host_engine=hd.contains("fusionVariant");
        const bool host_ring=hd.contains("separationMode"),ring=d.contains("separationMode");
        const bool radial=ring&&text(d,"separationMode")=="radial";
        const bool host_radial=host_ring&&text(hd,"separationMode")=="radial";
        if(!radial&&host_kind==TrussKind::None&&!host_engine&&!host_ring)continue;
        if(!ring&&!engine&&kind==TrussKind::None&&!host_radial)continue;
        const double angle=number(host,"angle");
        const double relative=number(candidate,"angle")-angle;
        if(std::abs(std::remainder(relative,PI/2))>1e-8)continue;
        const Vec2d origin{number(host,"x"),number(host,"y")};
        const auto span=std::abs(std::cos(relative))>.5?size:Vec2d{size.y,size.x};
        const double dx=(number(hd,"width")+span.x)*.5,dy=(number(hd,"height")+span.y)*.5;
        for(auto local:{Vec2d{dx,0},Vec2d{-dx,0},Vec2d{0,dy},Vec2d{0,-dy}}){
            // These normals are local to each part, independent of which
            // one was dragged. Adapter sides are sloped, not planar seats.
            const Vec2d normal=local/local.length();
            const Vec2d facing=rotate(normal*(-1.),-relative);
            if((host_engine&&normal.x<.99)||(engine&&facing.x<.99))continue;
            if(host_ring&&std::abs(host_radial?normal.y:normal.x)<.99)continue;
            if(ring&&std::abs(radial?facing.y:facing.x)<.99)continue;
            if(host_kind==TrussKind::Adapter&&(std::abs(normal.x)<.99||(engine&&normal.x>0)))continue;
            if(kind==TrussKind::Adapter&&(std::abs(facing.x)<.99||(host_engine&&facing.x>0)))continue;
            // Only widen the capture radius for large modular pairs. The
            // smaller face sets the limit, with an absolute cap of 1.54 m
            // at the editor's default attraction distance.
            const double host_face=host_kind==TrussKind::Adapter&&normal.x>0
                ?truss_narrow_span(host):number(hd,"height");
            double reach=distance;
            if(large_truss(kind)||large_truss(host_kind)||ring||host_ring){
                double face=local.x!=0?std::min(number(hd,"height"),span.y):std::min(number(hd,"width"),span.x);
                if(local.x!=0)face=std::min(face,host_face);
                if(kind==TrussKind::Adapter&&facing.x>0)face=std::min(face,truss_narrow_span(candidate));
                reach*=std::clamp(face/3.,1.,max_truss_snap_scale);
            }
            auto target=origin+rotate(local,angle);
            // Standard separators can be banked across either wide end of
            // a giant truss. Keep the centre detent, then offer a full-width
            // pitch for touching mounts and free sliding between detents.
            if(ring&&large_truss(host_kind)&&std::abs(normal.x)>.99&&
               host_face>6.&&
               !candidate.contains("separationHalf")&&span.y<=6.+1e-8){
                const double limit=(host_face-span.y)*.5;
                const auto tangent=rotate({0.,1.},angle);
                const double along=(pointer-target).dot(tangent);
                const double gap=(pointer-target).dot(rotate(normal,angle));
                if(limit>0.&&std::abs(gap)<=reach&&std::abs(along)>reach&&std::abs(along)<=limit+reach){
                    const double station=std::round(along/span.y)*span.y;
                    double offset=std::clamp(along,-limit,limit);
                    if(std::abs(station)<=limit+1e-8&&std::hypot(station-along,gap)<=reach)offset=station;
                    target=target+tangent*offset;
                }
            }
            const double shift=(target-pointer).length();
            if(shift>reach+1e-9||shift>=best)continue;
            auto placed=candidate;
            placed["x"]=target.x;placed["y"]=target.y;
            // A nearby engine's mounting axis can differ from world Y=0.
            // Respect the actual socket before falling back to the grid.
            const bool on_axis=centerline&&std::abs(assembly_part_center(c,placed).y)<1e-8;
            if(centerline&&!on_axis&&!engine&&!host_engine&&!ring&&!host_ring&&!large_truss(kind)&&!large_truss(host_kind))continue;
            if(std::abs(c.separation(placed,host))>1e-5||!valid_group(c,moving,baseline,placed,fixed))continue;
            best=shift;
            result=pose(placed);
            result["surfaceSnapped"]=true;
            if(on_axis)result["centerlineSnapped"]=true;
        }
    }
    return result;
}

Json magnetic_placement(const Catalog& c,const Json& candidate,const Json& moving,const Json& all,const std::string& root_id,double distance,bool centerline){auto* baseline=anchor_part(moving,candidate);if(!baseline)return pose(candidate);std::set<std::string> ids;for(const auto& p:moving)ids.insert(text(p,"id"));Json fixed=stationary_parts(moving,all);const Json* root=nullptr;for(const auto& p:all)if(text(p,"id")==root_id)root=&p;const auto& d=c.definition(candidate);auto category=text(d,"category");
    const bool fusion=d.contains("fusionVariant"),truss=modular_frame(candidate);
    const bool pod=(category=="tank"||category=="crew")&&
        std::any_of(fixed.begin(),fixed.end(),[](const auto& host){return release_ring(host);});
    if(truss||fusion||pod){
        auto snapped=truss_face_snap(c,candidate,moving,*baseline,fixed,distance,centerline);
        if(!snapped.is_null())return snapped;
    }
    // Preserve axial mounting around the chosen root, using actual mass centres.
    if(root&&!(fusion&&modular_frame(*root))&&!ids.count(root_id)&&text(*root,"id")!=text(candidate,"id")&&(category=="tank"||category=="crew"||category=="engine"||flag(d,"fixedLength")||text(d,"generatorKind")=="fission")){
        double angle=number(*root,"angle"),a=number(candidate,"angle")-angle;Vec2d axis{std::cos(angle),std::sin(angle)},center=assembly_part_center(c,candidate),offset=center-assembly_part_center(c,*root);double lateral=-offset.x*axis.y+offset.y*axis.x;
        if(std::abs(lateral)<=distance&&std::abs(std::sin(a))<=.26){
            auto aligned=candidate;aligned["angle"]=wrap_angle(angle+(std::cos(a)<0?PI:0));const auto after=assembly_part_center(c,aligned),target=center+Vec2d{lateral*axis.y,-lateral*axis.x};aligned["x"]=number(aligned,"x")+target.x-after.x;aligned["y"]=number(aligned,"y")+target.y-after.y;
            if(!centerline||centerline_slide(c,aligned,axis,distance)){
                aligned=corrected_surface(c,aligned,moving,*baseline,fixed,distance);const auto delta=assembly_part_center(c,aligned)-assembly_part_center(c,*root);
                if(std::abs(-delta.x*axis.y+delta.y*axis.x)<1e-7&&(!centerline||std::abs(assembly_part_center(c,aligned).y)<1e-8)&&valid_group(c,moving,*baseline,aligned,fixed)){auto result=pose(aligned);result["axiallyCentered"]=true;if(centerline)result["centerlineSnapped"]=true;return result;}
            }
        }
    }
    auto own=c.collision_polygons(candidate);double radius=0;Vec2d origin{number(candidate,"x"),number(candidate,"y")},center=assembly_part_center(c,candidate);for(const auto& ring:own)for(auto q:ring)radius=std::max(radius,(q-center).length());bool turret=d.contains("gunId")||d.contains("infraredId");auto support=own;if(is_ciws_definition(d)){support=ciws_magazine_geometry(d);for(auto& ring:support)for(auto& q:ring){if(flag(candidate,"mirrored"))q.y=-q.y;q=rotate(q,number(candidate,"angle"))+origin;}}else if(turret&&!own.empty())support={own.front()};auto mounts=exposed_edges(support);if(turret){double bottom=flag(candidate,"mirrored")?1:-1,angle=number(candidate,"angle");Vec2d mount{-bottom*std::sin(angle),bottom*std::cos(angle)};mounts.erase(std::remove_if(mounts.begin(),mounts.end(),[&](const Edge& e){return e.n.dot(mount)<=.99;}),mounts.end());}
    // Keep both release faces available even if the ring is rotated 180°.
    // Its narrow rim is not an automatic attachment surface.
    if(d.contains("separationMode")){
        mounts.erase(std::remove_if(mounts.begin(),mounts.end(),[&](const Edge& e){
            return !release_edge(e,candidate,d);
        }),mounts.end());
    }
    std::vector<Edge> plate;
    if(fusion)for(const auto& edge:mounts)if(fusion_mount_edge(edge,candidate,d))plate.push_back(edge);
    double best=std::numeric_limits<double>::infinity();Json result=pose(candidate);
    for(const auto& host:fixed){if(!text(candidate,"tankGroupId").empty()&&text(candidate,"tankGroupId")==text(host,"tankGroupId"))continue;double loX=1e100,loY=1e100,hiX=-1e100,hiY=-1e100;for(const auto& ring:c.collision_polygons(host))for(auto q:ring){loX=std::min(loX,q.x);hiX=std::max(hiX,q.x);loY=std::min(loY,q.y);hiY=std::max(hiY,q.y);}if(center.x<loX-radius-distance||center.x>hiX+radius+distance||center.y<loY-radius-distance||center.y>hiY+radius+distance)continue;const double reach=radius+std::min(distance,best),dx=std::max({loX-center.x,0.,center.x-hiX}),dy=std::max({loY-center.y,0.,center.y-hiY});if(dx*dx+dy*dy>reach*reach)continue;
        const auto* engine_def=truss?&c.definition(host):nullptr;
        const auto& usable_mounts=fusion&&modular_frame(host)?plate:mounts;
        const auto* ring_def=release_ring(host)?&c.definition(host):nullptr;
        for(const auto& edge:surface_edges(c,host)){
            if(ring_def&&!release_edge(edge,host,*ring_def))continue;
            if(engine_def&&engine_def->contains("fusionVariant")&&!fusion_mount_edge(edge,host,*engine_def))continue;
            auto tangent=(edge.b-edge.a)/edge.length;double u=(center-edge.a).dot(tangent);if(u< -radius-distance||u>edge.length+radius+distance)continue;
            std::vector<std::pair<double,Edge>> choices;
            for(auto mount:usable_mounts){
                double turn=wrap_angle(std::atan2(-edge.n.y,-edge.n.x)-std::atan2(mount.n.y,mount.n.x));choices.push_back({turn,mount});
            }// Parallel proxy edges can belong to different ears/rails. An arbitrary
            // top-three truncation can discard the only exposed mounting seat.
            auto projected_gap=[&](const auto& choice){auto mid=center+rotate(choice.second.mid-center,choice.first);return std::abs((edge.a-mid).dot(edge.n));};
            std::stable_sort(choices.begin(),choices.end(),[&](const auto& a,const auto& b){const double aa=std::abs(a.first),bb=std::abs(b.first);return aa<bb||(aa==bb&&projected_gap(a)<projected_gap(b));});
            for(const auto& choice:choices){double turn=choice.first;const auto& mount=choice.second;if(std::abs(turn)>PI/2+.01)continue;auto mid=center+rotate(mount.mid-center,turn);double gap=(edge.a-mid).dot(edge.n);if(std::abs(gap)>distance)continue;double score=std::abs(gap)+std::abs(turn)*.025;if(score>=best)continue;auto placed=candidate;auto rotated_origin=center+rotate(origin-center,turn);placed["x"]=rotated_origin.x+gap*edge.n.x;placed["y"]=rotated_origin.y+gap*edge.n.y;placed["angle"]=wrap_angle(number(candidate,"angle")+turn);
                const Vec2d before{number(placed,"x"),number(placed,"y")};if(centerline&&!centerline_slide(c,placed,tangent,distance))continue;const Vec2d slide=Vec2d{number(placed,"x"),number(placed,"y")}-before;score+=slide.length();if(score>=best)continue;
                double contact=(mid+edge.n*gap+slide-edge.a).dot(tangent);if(contact< -mount.length/2+1e-6||contact>edge.length+mount.length/2-1e-6||std::abs(c.separation(placed,host))>1e-5||!valid_group(c,moving,*baseline,placed,fixed))continue;if(score<best){best=score;result=pose(placed);result["surfaceSnapped"]=true;if(centerline)result["centerlineSnapped"]=true;}
            }
        }
    }return result;
}
}
Json magnetic_assembly_placement(const Catalog& c,const Json& candidate,const Json& moving,const Json& all,const std::string& root_id,double distance){return magnetic_placement(c,candidate,moving,all,root_id,distance,false);}
Json assembly_placement(const Catalog& c,const Json& candidate,const Json& moving,const Json& all,const std::string& root_id,double step,bool surface,bool grid){
    if(!(step>0)||!std::isfinite(step))throw std::invalid_argument("Grid step must be finite and positive");
    const auto pointer_center=assembly_part_center(c,candidate);const auto free=candidate;const auto free_center=assembly_part_center(c,free);const bool centered=std::abs(pointer_center.y)<=.22||std::abs(free_center.y)<=.22;const auto& effective=centered?free:candidate;const auto center=centered?free_center:pointer_center;
    if(surface){auto snapped=magnetic_placement(c,effective,moving,all,root_id,.22,centered);if(flag(snapped,"surfaceSnapped")||flag(snapped,"axiallyCentered"))return snapped;}
    auto result=pose(effective);
    if(centered){
        const auto* baseline=anchor_part(moving,candidate);const auto assembly=baseline?moving:Json::array({effective});const auto fixed=stationary_parts(assembly,all);const auto& from=baseline?*baseline:effective;
        result["y"]=number(result,"y")-center.y;result["centerlineSnapped"]=true;
        if(grid){auto gridded=result;gridded["x"]=number(gridded,"x")+std::round(center.x/step)*step-center.x;if(valid_group(c,assembly,from,gridded,fixed))return gridded;}
        if(valid_group(c,assembly,from,result,fixed))return result;
        // Collision safety wins when this attraction band contains no legal
        // centre-line pose. The surface fallback must not claim axis success.
        if(surface){auto snapped=magnetic_placement(c,effective,moving,all,root_id,.22,false);if(flag(snapped,"surfaceSnapped")||flag(snapped,"axiallyCentered"))return snapped;}
        result=pose(candidate);if(grid){auto gridded=pose(effective);gridded["x"]=number(gridded,"x")+std::round(center.x/step)*step-center.x;gridded["y"]=number(gridded,"y")+std::round(center.y/step)*step-center.y;if(valid_group(c,assembly,from,gridded,fixed))return gridded;}return result;
    }
    if(grid){result["x"]=number(result,"x")+std::round(center.x/step)*step-center.x;result["y"]=number(result,"y")+std::round(center.y/step)*step-center.y;}
    return result;
}
std::string armor_frame_drop_host(const Catalog& c,const Json& parts,Vec2d point){
    for(auto it=parts.rbegin();it!=parts.rend();++it)if(armor_frame_host_eligible(c,*it)&&assembly_part_contains(c,*it,point))return text(*it,"id");return {};
}

}
