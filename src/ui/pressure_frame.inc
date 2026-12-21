// A single material-space support cage per tank. Its geometry has no
// dependency on impact position, time, camera orientation or aperture size.
namespace pressure_frame {
struct SurfacePoint { Vec2d xy; double z; };
SurfacePoint project(double latitude,double longitude){
    const double s=std::sin(latitude),c=std::cos(latitude);
    const double u=c*std::cos(longitude),v=c*std::sin(longitude);
    constexpr double tilt=.438; // tilt of the rib axis in this spherical part
    return {{s*std::cos(tilt)-u*std::sin(tilt),v},s*std::sin(tilt)+u*std::cos(tilt)};
}

struct FrameCut {Vec2d center;double radius;};
struct Gap {double start,end;};

// Project cuts onto each individual span. Adjacent openings can uncover the
// same rib, so combine interrupted intervals before drawing the two ends.
void find_gaps(std::vector<Gap>& gaps,Vec2d from,Vec2d to,const std::vector<FrameCut>& cuts,double reach){
    gaps.clear();
    const auto axis=to-from;
    const double len2=axis.dot(axis);
    if(len2<1.e-16)return;
    for(const auto& cut:cuts){
        const auto delta=cut.center-from;
        const double t=delta.dot(axis)/len2;
        const auto side=delta-axis*t;
        const double h2=cut.radius*cut.radius*reach*reach-side.dot(side);
        if(h2<=0.)continue;
        const double half=std::sqrt(h2/len2);
        if(t-half<1.&&t+half>0.)gaps.push_back({t-half,t+half});
    }
    if(gaps.size()<2)return;
    std::sort(gaps.begin(),gaps.end(),[](Gap a,Gap b){return a.start<b.start;});
    size_t last=0;
    for(size_t i=1;i<gaps.size();++i){
        if(gaps[i].start<=gaps[last].end)gaps[last].end=std::max(gaps[last].end,gaps[i].end);
        else gaps[++last]=gaps[i];
    }
    gaps.resize(last+1);
}

void build(PartPainter p,Vec2d center,Vec2d radii,double exposure,bool detail,const Json& part,int index) {
    const double r=std::min(radii.x,radii.y),size=r*p.scale;
    if(size<1.||r<1.e-6)return;
    auto& mesh=*p.builder;
    const double cage=.972;
    std::vector<FrameCut> cuts;
    if(auto zones=part.find("cppSectionDamage");zones!=part.end()){
        for(const auto& zone:*zones){
            if(number(zone,"index")!=index||!zone.contains("frameCuts"))continue;
            for(const auto& cut:zone.at("frameCuts")){
                const double radius=number(cut,"radiusM");
                if(radius*p.scale<.35)continue;
                const Vec2d q{(number(cut,"x")-center.x)/radii.x,(number(cut,"y")-center.y)/radii.y};
                cuts.push_back({q,radius/r});
            }
        }
    }
    std::vector<Gap> gaps;
    auto material=[&](Vec2d v){return center+Vec2d{radii.x*v.x,radii.y*v.y};};
    auto screen=[&](Vec2d v){return p.point(material(v));};
    auto metal=[&](double value,double copper=0.){
        float l=float(std::clamp(value*exposure,0.,1.));
        return rgba(l*float(.916+.084*copper),l*float(.963-.281*copper),l*float(1.-.544*copper));
    };
    auto lighting=[](SurfacePoint q){return .34+.56*std::max(0.,.77*q.z+.46*q.xy.y-.44*q.xy.x);};
    // Recessed inner pressure liner. The rolled return at the limb and the
    // contact shadows remain in the same place under every individual tear.
    constexpr double ring[]={0.,.35,.68,.86,.931,.959,.969,.973,.978,.981,.986,.99,.996};
    constexpr double value[]={.201,.19,.147,.108,.068,.036,.145,.52,.22,.109,.37,.106,.043};
    const int steps=detail?112:56;
    for(int i=0;i<steps;++i){
        const auto a=rotate({1.,0.},2.*PI*i/steps),b=rotate({1.,0.},2.*PI*(i+1)/steps);
        auto shade=[&](Vec2d pt,int k){return metal(value[k]*(1.+(.22*pt.y-.105*pt.x)*ring[k]));};
        for(int k=0;k<12;++k)mesh.quad(screen(a*ring[k]),screen(b*ring[k]),screen(b*ring[k+1]),screen(a*ring[k+1]),
            shade(a,k),shade(b,k),shade(b,k+1),shade(a,k+1));
    }
    const int latitude_count=r<4.?3:r<12.?4:6;
    const int longitudes=r<4.?12:r<12.?16:24;
    const double pitch=(PI*.5-.115)/latitude_count, step=2.*PI/longitudes;
    const double gauge=r<4.?.014:r<12.?.011:.008;
    // Parameter-space ribbons turn and foreshorten with the sphere. Project
    // the full I-section, including its dark web and polished flange edges.
    auto rail=[&](double a,double b,double c,double d,double half,double tint,int pieces,double level){
        constexpr double side[]={-1.44,-1.,-.82,-.52,.12,.53,.83,1.,1.32};
        constexpr double lux[]={.118,.032,.247,.51,.234,.715,.88,.218,.112};
        const bool simple=(!detail||size*half<.83);
        const auto point=[&](double t){return project(a+(c-a)*t,b+(d-b)*t);};
        // One fixed extent per rib, independent of the number of segments
        // used to tessellate it. Narrow service lines can hang past a flange.
        const double reach=tint>.9?.72:.918+.102*std::sin(a*46.1+b*13.4+c*8.9+d*4.2);
        SurfacePoint first=point(0.);
        for(int i=1;i<=pieces;++i){
            const auto last=point(double(i)/pieces);
            if(std::min(first.z,last.z)>-.026){
                Vec2d axis=last.xy-first.xy;
                if(axis.length()>1.e-8){
                    auto normal=[&](double t){
                        const auto delta=point(t+.0001).xy-point(t-.0001).xy;
                        return Vec2d{-delta.y,delta.x}/std::max(delta.length(),1.e-12);
                    };
                    const auto n0=normal(double(i-1)/pieces),n1=normal(double(i)/pieces);
                    auto pos=[&](const SurfacePoint& v,Vec2d n,double f){
                        auto q=v.xy*cage+n*(half*f*(.23+.77*std::max(0.,v.z)));
                        if(q.length()>.975)q=q*(.975/q.length());
                        return screen(q);
                    };
                    auto shade=[&](SurfacePoint v,int k){return metal(lux[k]*level*lighting(v),tint);};
                    auto span=[&](double lo,double hi){
                        if(hi-lo<1.e-7)return;
                        auto at=[&](double t)->SurfacePoint{
                            if(t<=0.)return first;
                            if(t>=1.)return last;
                            return {first.xy+axis*t,first.z+(last.z-first.z)*t};
                        };
                        const auto left=at(lo),right=at(hi);
                        const auto a0=n0+(n1-n0)*lo,a1=n0+(n1-n0)*hi;
                        if(simple)mesh.quad(pos(left,a0,-1.),pos(right,a1,-1.),pos(right,a1,1.),pos(left,a0,1.),
                            shade(left,2),shade(right,2),shade(right,5),shade(left,5));
                        else for(int j=0;j<8;++j)
                            mesh.quad(pos(left,a0,side[j]),pos(right,a1,side[j]),pos(right,a1,side[j+1]),pos(left,a0,side[j+1]),
                                      shade(left,j),shade(right,j),shade(right,j+1),shade(left,j+1));
                    };
                    if(!cuts.empty())find_gaps(gaps,first.xy*cage,last.xy*cage,cuts,reach);
                    if(gaps.empty())span(0.,1.);
                    else{
                        const double len=axis.length();
                        // Facets and stretched slivers follow the local rail
                        // direction. Never reconnect the two interrupted ends.
                        auto broken_end=[&](double t,double sign,double room){
                            const auto end=(first.xy+axis*t)*cage;
                            const double depth=std::max(0.,first.z+(last.z-first.z)*t);
                            const double width=half*(.23+.77*depth);
                            const auto forward=axis*(sign/len);
                            const Vec2d cross{-forward.y,forward.x};
                            const double along=std::min(width,room*.22);
                            const double seed=end.x*131.+end.y*54.+sign;
                            auto tip=[&](double x,double y){
                                return screen(end+forward*(along*x)+cross*(width*y));
                            };
                            const auto black=metal(.075),iron=metal(.32,tint),bright=metal(.99,tint);
                            const auto dull=metal(.49,tint);
                            auto clear=metal(.093);
                            clear.a=0.;
                            mesh.quad(tip(-1.7,-1.),tip(-1.7,1.),tip(.03,1.),tip(.03,-1.),
                                      clear,clear,black,metal(.14,.27));
                            const int strips=simple?2:8;
                            const double slope=.3*std::sin(seed);
                            auto edge=[&](int k){
                                return .52+.20*std::sin(seed+k*2.56)+.12*std::cos(seed+k*.8)+slope*(2.*k/strips-1.);
                            };
                            for(int k=0;k<strips;++k){
                                const double y0=2.*k/strips-1.,y1=2.*(k+1)/strips-1.;
                                const double a=edge(k),b=edge(k+1);
                                const auto t0=tip(a,y0),t1=tip(b,y1);
                                const auto shine=k%3==1?bright:dull;
                                mesh.quad(tip(0.,y0),tip(0.,y1),t1,t0,iron,black,black,iron);
                                mesh.quad(t0,t1,tip(b+.13,y1),tip(a+.13,y0),black,iron,shine,bright);
                            }
                            if(simple&&width*size<.38)return;
                            for(double s:{-1.,1.}){
                                const double stretch=.94+.35*std::sin(seed+2.*s);
                                const double bend=s*(1.+.24*std::cos(seed+s));
                                const double crease=bend+.37*std::sin(seed*3.17+s);
                                mesh.quad(tip(.02,s),tip(.02,s*.62),tip(stretch,bend-s*.34),tip(stretch,bend),
                                          iron,black,dull,bright);
                                mesh.quad(tip(stretch,bend),tip(stretch,bend-s*.34),
                                          tip(stretch+.31,crease-s*.17),tip(stretch+.46,crease),
                                          bright,dull,black,iron);
                            }
                            // Kinked copper tube. Keep both shaded sides and
                            // the cut face attached to the surviving pipe.
                            if(tint>.9&&width*size>.55){
                                const double direction=sign*std::cos(5.*a);
                                auto line=[&](double t,double side){
                                    const double u=t*t;
                                    return screen(end+forward*(std::min(room*.28,width*7.)*t)+
                                        cross*(width*(direction*(7.*u-3.*u*t)+side*(1.-.4*t))));
                                };
                                for(int j=0;j<5;++j){
                                    const double u=j*.2,v=(j+1)*.2;
                                    mesh.quad(line(u,-1.),line(u,0.),line(v,0.),line(v,-1.),black,bright,bright,black);
                                    mesh.quad(line(u,0.),line(u,1.),line(v,1.),line(v,0.),bright,iron,iron,bright);
                                }
                            }
                        };
                        double cursor=0.;
                        for(const auto& gap:gaps){
                            if(gap.start>cursor)span(cursor,gap.start);
                            const double room=len*cage*(gap.end-gap.start);
                            if(gap.start>0.)broken_end(gap.start,1.,room);
                            if(gap.end<1.)broken_end(gap.end,-1.,room);
                            cursor=gap.end;
                        }
                        if(cursor<1.)span(cursor,1.);
                    }
                }
            }
            first=last;
        }
    };
    for(int i=-latitude_count;i<latitude_count;++i){
        for(int j=0;j<longitudes;++j){
            const double a=i*pitch,b=(j+.5)*step;
            if(project(a+pitch*.5,b+step*.5).z<-.04)continue;
            bool reverse=((j+i)&1)!=0;
            rail(a,b+(reverse?step:0.),a+pitch,b+(reverse?0.:step),gauge*.46,.09,4,.63);
        }
    }
    for(int j=0;j<longitudes;++j){
        const auto lon=(j+.5)*step;
        rail(-PI*.5,lon,PI*.5,lon,gauge*(j%3==0?1.54:.91),0.,detail?42:24,1.);
    }
    for(int i=-latitude_count;i<=latitude_count;++i){
        const double a=i*pitch;
        rail(a,-PI,a,PI,gauge*(i==0?2.75:(i%3==0?1.6:1.)),.05,detail?88:44,1.12);
        if(i==0||std::abs(i)==latitude_count/2){
            rail(a+.036,-PI,a+.036,PI,.0058,.93,detail?92:48,1.19);
            rail(a+.053,-PI,a+.053,PI,.0033,.13,detail?92:48,1.);
        }
    }
    if(detail)for(int j=0;j<longitudes;++j)for(int i=1-latitude_count;i<latitude_count;++i){
        const double lat=i*pitch,lon=(j+.5)*step;
        const auto q=project(lat,lon);
        if(q.z<.11)continue;
        // The fishplate and its bolts go with the severed joint.
        if(std::any_of(cuts.begin(),cuts.end(),[&](const FrameCut& cut){
            return (q.xy*cage-cut.center).length()<cut.radius+.009;
        }))continue;
        const Vec2d u=(project(lat+.025,lon).xy-q.xy)*cage;
        const Vec2d v=(project(lat,lon+.024/std::cos(lat)).xy-q.xy)*cage;
        auto pt=[&](double x,double y){return material(q.xy*cage+u*x+v*y);};
        auto l=lighting(q);
        auto corner=[&](double x,double y){return p.point(pt(x,y));};
        mesh.quad(corner(-1.19,-.96),corner(1.19,-.96),corner(1.19,.96),corner(-1.19,.96),
                  metal(l*.157),metal(l*.28),metal(l*.55),metal(l*.32));
        p.line(pt(-1.18,.94),pt(1.18,.94),metal(l*.85),std::max(.55,size*.0018));
        if(size>165.)for(double x:{-.69,.69})for(double y:{-.58,.58}){
            p.ellipse(pt(x,y),r*.0048,r*.0048,metal(.053),Color(),0.,6);
            p.ellipse(pt(x-.027,y+.04),r*.0029,r*.0029,metal(l*.91),Color(),0.,6);
        }
    }
    // Axial service cap and concentric socket, sharing the pole of the ribs.
    const double x=std::cos(.438)*cage;
    PartMesh socket;
    if(!cuts.empty())p.builder=&socket;
    auto collar=[&](double radius,double l,double warm=0.){
        p.ellipse(material({x,0.}),r*.413*radius,r*radius,metal(l,warm),Color(),0.,44);
    };
    collar(.135,.033);collar(.122,.42);collar(.113,.17);collar(.092,.55);collar(.086,.088);
    collar(.077,.25,.76);collar(.068,.094);collar(.053,.36);collar(.045,.065);
    if(detail)for(int i=0;i<12;++i){
        const auto t=i*PI/6;
        auto q=material({x+.042*std::cos(t),.103*std::sin(t)});
        p.ellipse(q,.003*r,.005*r,metal(.78),Color(),0.,6);
    }
    if(!cuts.empty()){
        // Keep the pressure liner underneath. Only clip the socket layer.
        for(const auto& cut:cuts){
            if((cut.center-Vec2d{x,0.}).length()>.136+cut.radius)continue;
            std::vector<Vector2> outline;
            for(int j=0;j<12;++j)
                outline.push_back(screen(cut.center+rotate({cut.radius,0.},j*PI/6.)));
            cut_visual_opening(socket,std::move(outline));
        }
        if(mesh.reserve(socket.vertices.size())){
            mesh.vertices.insert(mesh.vertices.end(),socket.vertices.begin(),socket.vertices.end());
            mesh.colors.insert(mesh.colors.end(),socket.colors.begin(),socket.colors.end());
        }
    }
}
}
