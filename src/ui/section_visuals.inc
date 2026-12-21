// Geometry for an entire beam, including its original clamps, can be shared
// by several separate hulls. Clip each surviving interval directly from that
// original beam. Never feed yesterday's cut faces into the next cut.
using TrussIntervals=std::vector<std::vector<TrussSpan>>;
bool truss_joint_present(const TrussIntervals& owned,size_t id,double t){
    for(const auto& span:owned[id])if(t>=span.from-1.e-9&&t<=span.to+1.e-9)return true;
    return false;
}

void truss_fracture_end(const PartPainter& p,const TrussSpan& span,size_t start,size_t stop,
                        double sign,double sun,bool detail){
    auto& batch=*p.builder;
    const auto& beam=span.geometry;
    const size_t id=span.beam;
    const auto axis=beam.b-beam.a;
    const double length=axis.length(),d=beam.width;
    if(length<1.e-8||start==stop||batch.rejected)return;
    const double depth=std::min(.25*d,.13*length);
    const Vec2d u=axis/length,n{-u.y,u.x},c=sign>0?beam.b:beam.a;
    const auto origin=p.point(c);
    const auto tangent=(p.point(u)-p.point({0,0})).normalized();
    const auto normal=(p.point(n)-p.point({0,0})).normalized();
    const double seed=id*1.57+sign*2.3,zone=std::min(.78*d,.44*length);
    // Fold just the broken end, retaining the longitudinal steel highlights.
    for(size_t k=start;k<stop;++k){
        auto& v=batch.vertices[k];
        const auto delta=Vector2(v.x,v.y)-origin;
        const auto dist=double(delta.dot(tangent))*sign/p.scale;
        if(dist>depth*.1||dist<-zone)continue;
        const double t=delta.dot(normal)/(p.scale*d);
        const double shear=.15*std::sin(seed+11*t)+.38*std::sin(seed+4*t)+
            .05*std::sin(seed+31*t)+.07*std::sin(seed+72*t);
        const auto shift=tangent*float(sign*p.scale*depth*shear*std::clamp(1.+dist/zone,0.,1.));
        v.x+=shift.x;v.y+=shift.y;
        batch.colors[k]=batch.colors[k].darkened(float(.38*std::exp(-std::abs(dist)/(.23*d))));
    }
    if(!detail||d*p.scale<2.||depth*p.scale<.36||length<.6*d||
       batch.vertices.size()+2200>size_t(batch.vertex_limit))return;
    auto steel=[&](double v,double bronze){
        const float c=float(v*(.20+.80*sun));
        return rgba(c,c*float(1.-.14*bronze),c*float(1.-.27*bronze));
    };
    const double phase=id*.377+sign*2.3;
    auto tip=[&](double x,double y){return c+u*(sign*x*depth)+n*(y*d);};
    auto tube=[&](double y,double r,double extent,double deflect,double warm){
        // Recessed bore, narrow machined rim and an asymmetric kink
        // where each individual feed has lost its support.
        auto end=[&](double t,double reach){
            return tip(reach-.105*t+(r*d/depth)*.39*std::sqrt(std::max(0.,1.-t*t)),y+deflect+r*t);
        };
        for(int i=0;i<10;++i){
            double t=i*.2-1.,s=t+.2;
            auto wall=[&](double value){return steel(.21+.6*std::exp(-9.*std::pow(value-.29,2)),warm);};
            auto shade=[&](double t){return wall(t).darkened(.34f);};
            auto fade=wall(t);fade.a=0;
            auto join=[&](double q){return tip(-.32,y+r*q);};
            batch.quad(p.point(tip(-1.37,y+r*t)),p.point(join(t)),p.point(join(s)),p.point(tip(-1.37,y+r*s)),
                       fade,wall(t),wall(s),fade);
            batch.quad(p.point(join(t)),p.point(end(t,extent)),p.point(end(s,extent)),p.point(join(s)),
                       wall(t),shade(t),shade(s),wall(s));
            p.line(end(t,extent),end(s,extent),steel(.75-.31*t,warm),std::clamp(d*r*p.scale*.10,.55,1.8));
        }
        if(r*d*p.scale>3.){
            for(int i=0;i<9;++i){
                const double t=i*.2-.9,s=t+.2;
                auto back=[&](double x){return end(x,extent-.59*r*d/depth*std::sqrt(1.-x*x));};
                p.poly({back(t),back(s),end(s,extent-.012),end(t,extent-.012)},steel(.08+.056*t,warm));
            }
        }
    };
    if(beam.role==TrussRole::Spine){
        tube(.203,.13,.94+.33*std::sin(phase),.044*sign,.04);
        tube(-.032,.078,.71-.41*std::cos(phase+.1),-.016,.65);
        tube(-.218,.054,.83+.56*std::cos(phase),.029*sign,0.);
        tube(-.316,.028,1.07+.67*std::sin(phase+.7),-.043,.9);
    }
    if(beam.role!=TrussRole::Stay){
        for(double edge:{-.46,.46})tube(edge,.031,.47+.32*std::cos(phase+edge*6.),edge*.12,.1);
    }
}

void cut_member_surface(const PartPainter& p,const TrussBeam& beam,const std::vector<TrussSpan>& spans,
                        size_t start,double sun,bool detail){
    auto& batch=*p.builder;
    if(batch.rejected||batch.vertices.size()==start)return;
    if(spans.size()==1&&spans.front().from==0.&&spans.front().to==1.)return;
    struct Sample { Vector2 at; Color tint; double t; };
    const auto origin=p.point(beam.a),axis=p.point(beam.b)-origin;
    const double length2=axis.dot(axis);
    if(length2<=0.){batch.rejected=true;return;}
    std::vector<Sample> source;
    source.reserve(batch.vertices.size()-start);
    for(size_t i=start;i<batch.vertices.size();++i){
        const auto& v=batch.vertices[i];
        const auto at=Vector2(v.x,v.y);
        source.push_back({at,batch.colors[i],(at-origin).dot(axis)/length2});
    }
    batch.vertices.resize(start);batch.colors.resize(start);
    // A triangle clipped by two parallel planes has at most five corners.
    auto clip=[](const Sample* input,int count,Sample* output,double edge,double sign){
        int n=0;
        for(int i=0;i<count;++i){
            const auto& a=input[i];
            const auto& b=input[(i+1)%count];
            const double da=(a.t-edge)*sign,db=(b.t-edge)*sign;
            if(da>=0.)output[n++]=a;
            if((da<0.&&db>0.)||(da>0.&&db<0.)){
                const float t=float(da/(da-db));
                output[n++]={a.at.lerp(b.at,t),a.tint.lerp(b.tint,t),edge};
            }
        }
        return n;
    };
    for(const auto& span:spans){
        const size_t first=batch.vertices.size();
        for(size_t j=0;j<source.size();j+=3){
            const Sample* in=&source[j];
            Sample left[5],right[6];
            int n=3;
            if(span.from>0.){n=clip(in,n,left,span.from,1.);in=left;}
            if(span.to<1.){n=clip(in,n,right,span.to,-1.);in=right;}
            for(int i=2;i<n;++i)batch.triangle(in[0].at,in[i-1].at,in[i].at,
                                              in[0].tint,in[i-1].tint,in[i].tint);
            if(batch.rejected)return;
        }
        const size_t last=batch.vertices.size();
        if(span.from>0.)truss_fracture_end(p,span,first,last,-1.,sun,detail);
        if(span.to<1.)truss_fracture_end(p,span,first,last,1.,sun,detail);
    }
}

// Build these marks before clip_surface_marks. The coverage comes from the
// real painted rods and collars, so even the soot stops at an open bay.
void torn_engine_sections(const PartPainter& p,const Json& part,double sun){
    const auto sections=part.find("cppSectionDamage");
    if(sections==part.end())return;
    for(const auto& zone:*sections){
        if(!engine_section(zone))continue;
        const auto t=engine_tear(part,zone);
        const double exposure=.31+.69*sun;
        auto steel=[&](double light,double alpha=1.){
            const float v=float(light*exposure);
            return p.shade(Color(.94f*v,.978f*v,v,float(alpha)));
        };
        // A smooth inner wall meets the actual aperture. Independently
        // displaced ridges around it expose torn metal and heat-tinted layers.
        auto ring=[&](int n,double base,double ripple){
            const auto d=t.torn&&n%2?(t.edge(n-1)+t.edge(n+1))*.5:t.edge(n);
            const double angle=(n%24)*PI/12.;
            const double rough=.57*std::sin(3.*angle+t.phase)+.41*std::sin(9.*angle-t.phase*2.)
                               +.31*std::cos(11.*angle+t.phase);
            return p.point(t.center+d*(base+ripple*rough*(t.torn?1.:t.melt?.17:.53)));
        };
        const auto center=p.point(t.center);
        for(int i=0;i<24;++i){
            const double a=i*PI/12.;
            const double grain=.5+.5*std::cos(15.*a+t.phase*3.);
            const double shine=.29+.39*std::max(0.,std::cos(a-1.15))+.21*grain;
            auto band=[&](double inner,double inner_ripple,double outer,double outer_ripple,Color ca,Color cb){
                p.builder->quad(ring(i,inner,inner_ripple),ring(i+1,inner,inner_ripple),
                                ring(i+1,outer,outer_ripple),ring(i,outer,outer_ripple),ca,ca,cb,cb);
            };
            const auto shade=steel(.065+.045*grain,.91);
            if(!(t.aperture>0.)){
                // A shallow graze retains the brushed metal substrate.
                const auto floor=steel(.23+.08*grain,.58);
                p.builder->triangle(center,ring(i,.68,0.),ring(i+1,.68,0.),steel(.42,.33),floor,floor);
                band(.68,0.,.82,.12,floor,steel(.72,.78));
                band(.82,.12,1.47,.22,steel(.31,.57),steel(.14,0.));
                continue;
            }
            if(t.melt){
                // Rounded resolidified bead with a subdued bronze / blue
                // oxide gradient. The engine temperature controls emission.
                const double light=.56+.28*std::cos(a-1.24);
                band(t.aperture,0.,.752,.032,steel(.031),steel(.24));
                band(.752,.032,.836,.056,steel(.28),steel(light+.13));
                band(.836,.056,.976,.06,steel(light),steel(.17));
                band(.976,.06,1.19,.066,Color(.31,.22,.136,.79),Color(.195,.21,.274,.66));
                band(1.19,.066,1.86+.41*t.wear,.3,Color(.14,.153,.187,.65),steel(.14,0.));
                continue;
            }
            // A dark recessed edge, a bevel catching the light, a narrow
            // sheared edge and a broad outward fade into undamaged metal.
            band(t.aperture,0.,.824,.052,steel(.028),steel(.10+.18*shine));
            band(.824,.052,.965,.107,steel(.12+.22*grain),steel(shine));
            band(.965,.107,1.036,.091,steel(shine+.16),steel(.25+.26*grain));
            band(1.036,.091,1.18,.133,shade,Color(.14,.113,.092,.74));
            band(1.18,.133,1.86+.22*t.wear,.31,Color(.115,.096,.086,.68),Color(.092,.088,.082,0.));
            if(grain>.63){
                const auto from=ring(i,1.035,.091),to=ring(i+1,1.035,.091);
                const auto end=ring(i,1.29+.35*grain,.16);
                const auto sliver=(to-from)*.12f;
                p.builder->quad(from,from+sliver,end+sliver*.28f,end,
                                steel(.87),steel(.46),steel(.53,.12),steel(.75,.15));
            }
        }
        if(t.melt)continue;
        // Narrow fractures follow the member. A fine bright facet against
        // the dark seam gives depth without placing stray triangles in space.
        for(double side:{-1.,1.}){
            auto q=t.center+t.u*(side*.96);
            for(int step=0;step<4;++step){
                const double change=std::sin(t.phase+side*step*3.61);
                auto next=q+t.u*(side*(.235+.13*change))+t.v*(.14*change);
                auto width=t.v*(.061-.012*step);
                auto strip=[&](Vec2d offset,Vec2d span,Color color){
                    p.builder->quad(p.point(q+offset),p.point(next+offset),p.point(next+offset+span*.73),
                                    p.point(q+offset+span),color,color,color,color);
                };
                strip({},width,steel(.033,.93));
                strip(width,width*.48,steel(.81,.66));
                q=next;
            }
        }
    }
}

// The outside skin and the internal cage are separate cached meshes. Each
// opening removes material from the skin. Only exposed lips are added back.
void torn_pressure_shell(PartPainter p,PartMesh& body,PartMesh& inner,PartMesh& marks,const Json& part,double sun,bool detail,CachedPartMesh& entry,const FusionMask* fusion_clip=nullptr){
    const auto zones=part.find("cppSectionDamage");
    if(zones==part.end()||flag(part,"cppFragment"))return;
    p.builder=&marks;
    std::vector<PressureOpening> holes;
    std::map<double,PartMesh> molten;
    const float light=float(.26+.74*sun);
    auto alloy=[&](double value,double alpha=1.){return Color(float(.96*value*light),float(.98*value*light),float(value*light),float(alpha));};
    for(const auto& zone:*zones){
        const auto hole=pressure_opening(zone);
        if(hole.width*std::min(hole.radii.x,hole.radii.y)*p.scale<.42)continue;
        if(std::none_of(holes.begin(),holes.end(),[&](const auto& a){return a.index==hole.index;})){
            auto frame=p;frame.builder=&inner;
            pressure_frame::build(frame,hole.center,hole.radii,.245+.65*sun,detail,part,hole.index);
        }
        holes.push_back(hole);
    }
    if(holes.empty())return;
    body.vertex_limit=PartMesh::max_vertices*3;
    for(const auto& hole:holes){
        const double span=std::min(hole.radii.x,hole.radii.y)*hole.width*p.scale;
        const int sides=span<9.?10:hole.torn?16:24;
        std::vector<Vector2> outline;
        for(int i=0;i<sides;++i)outline.push_back(p.point(hole.at(i*2.*PI/sides)));
        cut_visual_opening(body,std::move(outline));
    }
    for(const auto& hole:holes){
        const double span=std::min(hole.radii.x,hole.radii.y)*hole.width*p.scale;
        const int count=span>55?144:span>14?72:32;
        if(marks.vertices.size()+count*48>size_t(marks.vertex_limit))continue;
        const auto phase=hole.phase;
        auto* hot=hole.melt&&hole.melt_time>=0.?&molten[hole.melt_time]:nullptr;
        auto covered=[&](Vec2d q){
            for(const auto& other:holes)
                if(&other!=&hole&&other.index==hole.index&&other.covers(q))return true;
            return false;
        };
        auto ripple=[&](double t){
            if(hole.melt)return .012*std::sin(4*t+phase)+.009*std::sin(11*t-phase);
            const auto rough=.33*std::sin(5*t+phase)+.19*std::cos(7*t-phase)+.19*std::cos(13*t+phase)
                            +.15*std::sin(21*t+2.*phase)+.17*std::sin(33*t+phase);
            return (hole.torn?.172:.057)*rough;
        };
        for(int i=0;i<count;++i){
            const double t=2.*PI*i/count,u=2.*PI*(i+1)/count,a=(t+u)*.5;
            if(covered(hole.at(a)))continue;
            const double jag=ripple(t),next=ripple(u);
            const double lip=hole.torn?.921:hole.melt?.962:.935;
            const double grain=.5+.5*std::sin(a*17+phase+1.8*std::cos(a*8.-phase));
            const double shine=std::clamp(.41+.23*std::cos(a+phase)+.20*grain-.66*(next-jag),.18,.96);
            auto band=[&](double r0,double w0,double r1,double w1,Color s,Color e){
                marks.quad(p.point(hole.at(t,r0+jag*w0)),p.point(hole.at(u,r0+next*w0)),
                           p.point(hole.at(u,r1+next*w1)),p.point(hole.at(t,r1+jag*w1)),s,s,e,e);
            };
            // Shadow on the actual recessed ribs, then the thickness of
            // the liner, fractured core and folded outer metal, in that order.
            band(lip-(hole.torn?.16:.27),.84,lip,1.,alloy(.023,0.),alloy(.018,.83));
            band(lip,1.,lip+.038,.96,alloy(.035),alloy(.154));
            if(hole.melt){
                const double l=.48+.31*std::cos(a+phase);
                // Solidified, rounded bead with uneven width and a narrow
                // band of heat tint. The cavity stays clear as the rim cools.
                const double bead=1.056;
                band(.993,.94,1.017,.90,alloy(l+.37),alloy(l+.06));
                band(1.017,.90,bead,.79,alloy(l),alloy(l*.28));
                band(bead,.79,1.117,.7,Color(.35,.193,.084,.92),Color(.30,.196,.205,.82));
                band(1.117,.7,1.19,.66,Color(.30,.196,.205,.82),Color(.115,.166,.296,.76));
                band(1.19,.66,1.405,.42,Color(.115,.166,.296,.76),alloy(.21,0.));
                if(hot&&hot->vertices.size()+36<size_t(hot->vertex_limit)){
                    auto glow=[&](double start,double stop,Color inner,Color outer){
                        hot->quad(p.point(hole.at(t,start+jag)),p.point(hole.at(u,start+next)),
                                  p.point(hole.at(u,stop+next)),p.point(hole.at(t,stop+jag)),inner,inner,outer,outer);
                    };
                    const double k=.5+.30*std::sin(5*a-phase)+.20*std::sin(11*a+phase);
                    const auto white=Color(1.,.891+.105*k,.47+.49*k,1.);
                    const auto gold=Color(1.,.39+.26*k,.027,.96);
                    const auto red=Color(.94,.102+.11*k,.012,.68);
                    glow(.76,.94,Color(1.,.21,.008,0.),red);
                    glow(.94,.984,red,white);
                    glow(.984,bead,white,gold);
                    glow(bead,1.165,gold,red);
                    glow(1.165,1.32,red,Color(1.,.143,.012,.33));
                    glow(1.32,1.77,Color(1.,.143,.012,.33),Color(1.,.08,.003,0.));
                }
                continue;
            }
            const double outer=hole.torn?1.054:1.043;
            // The outer face returns to the original painted skin. Keep the
            // deep shadow on the inside, not as a dark halo around the hole.
            band(lip+.038,.96,outer,.35,alloy(.29+.23*shine),alloy(.69+.17*shine,.85));
            band(outer,.35,outer+.057,.32,alloy(.67,.79),alloy(.73,0.));
            const double ridge=lip+.046;
            band(lip+.026,1.,ridge,.91,alloy(.92*shine+.13),alloy(shine*.72));
            if(hole.torn&&grain>.49){
                band(ridge,.93,.991,.56,alloy(shine+.14,.96),alloy(shine*.76,.86));
            }
            if(span>28.&&grain>.944&&jag>.006&&next<jag&&i%2==0){
                auto start=hole.at(a,outer+.35*ripple(a));
                const double bend=.043*std::sin(i*2.766+phase);
                auto elbow=hole.at(a+bend,1.107+.089*grain);
                auto tip=hole.at(a-.84*bend,1.165+.089*std::cos(7*a)+.094*grain);
                if(!covered(elbow)&&!covered(tip)){
                    p.line(start,elbow,alloy(.145,.85),std::max(.6,span*.0072));
                    p.line(elbow,tip,alloy(.14,.65),std::max(.46,span*.0041));
                }
            }
        }
    }
    for(auto& [stamp,layer]:molten){
        if(fusion_clip)fusion_clip->clip(layer);
        const auto bytes=layer.vertices.size()*sizeof(float)*14;
        auto mesh=layer.finish();
        if(mesh.is_valid()){
            entry.rim_bytes+=bytes;
            entry.hot_rims.push_back({stamp,mesh});
        }
    }
}
