// A stay is one member for impact and fracture. The eye, swaged ferrule
// and tensioning barrel ride on the same centreline. Short fan stays omit
// the long adjuster, so joints cannot overlap on a tapered bay.
void truss_stay(const Steelwork& k,const TrussBeam& b,bool detail){
    const auto delta=b.b-b.a;
    const double len=delta.length(),d=b.width,px=d*k.p.scale;
    const auto axis=delta/len;
    if(px<2.1||!detail){
        k.flat(b.a,b.b,std::max(d,.73/k.p.scale),px<.6?.37:.58);
    }else k.bar(b.a,b.b,d,.91);
    if(!detail||px<.38)return;
    const double t=std::min(d,len/48.);
    for(double side:{-1.,1.}){
        auto at=[&](double s){return (side>0?b.a:b.b)+axis*(s*side*t);};
        k.bar(at(2),at(9),2.5*t,.68);
        k.bar(at(8),at(11),1.82*t,.92);
        if(px>1.4){
            k.bar(at(6.8),at(7.6),2.62*t,1.);
            k.bar(at(9.5),at(10.2),2.04*t,.88,.42);
        }
    }
    if(len<66*d)return;
    const auto at=[&](double s){return b.a+axis*(len*.27+s*t);};
    k.bar(at(-5),at(5),3.45*t,.99,.36,true);
    if(px>.7)for(double s:{-1.,1.})k.bar(at(4.15*s),at(5.40*s),3.9*t,.86);
}

// Recessed cable tray and pipe clamps. Cross-member station distances, not
// texture coordinates, drive the number of restraints on each service run.
void truss_raceway(const Steelwork& k,const TrussBeam& b,bool center){
    const auto v=b.b-b.a;
    const double len=v.length(),d=b.width,px=d*k.p.scale;
    if(px<3.)return;
    const auto a=v/len,n=Vec2d{-a.y,a.x};
    auto path=[&](double c,double t,double value,double warm=0.){
        auto off=n*(c*d);
        k.bar(b.a+off,b.b+off,d*t,value,warm);
    };
    if(center){
        path(.203,.263,1.06);
        path(-.032,.157,.85,.62);
        path(-.218,.109,.49);
        path(-.316,.056,.89,.85);
        if(px>15.)path(-.143,.037,.81,.07);
    }else{
        path(.146,.138,.72);
        path(-.012,.112,.39);
        path(-.14,.076,.84,.88);
    }
    if(px<6.)return;
    const int count=std::clamp(int(std::round(len/(center?3.6:4.7))),3,28);
    for(int i=1;i<count;++i){
        Vec2d pt=b.a+v*(double(i)/count);
        const double rise=center?.37:.265;
        auto u=pt-n*(rise*d),z=pt+n*(rise*d);
        k.flat(u,z,.15*d,.14);
        k.bar(u,z,.092*d,.92);
        if(!center||px<13.)continue;
        if(i%3==0){
            auto c=pt+n*(.203*d);
            for(double s:{-1.,1.}){
                auto mid=c+a*(s*.112*d);
                k.bar(mid-a*(.055*d),mid+a*(.055*d),d*.325,.95,.16);
            }
        }
    }
}

// Side branch from the main manifold to a chord. Pipe, a narrower loom,
// saddle straps and return elbows fit inside the post's projected width.
void truss_riser(const Steelwork& k,Vec2d start,Vec2d end,double d,bool seat){
    auto v=end-start;
    const double len=v.length(),px=d*k.p.scale;
    if(px<3.4||len<1.45*d)return;
    Vec2d axis=v/len,n{axis.y,-axis.x};
    auto at=[&](double s,double dx){return start+v*s+n*(d*dx);};
    k.bar(at(0,.12),at(1,.12),.144*d,.93);
    k.bar(at(0,-.091),at(1,-.091),.081*d,.58,.68);
    if(px<6.)return;
    int count=std::clamp(int(len/(seat?2.35:3.5)),2,12);
    for(int i=1;i<count;++i){
        const double s=double(i)/count;
        k.bar(at(s,-.274),at(s,.274),.111*d,.88);
        if(seat&&px>11.)for(double side:{-1.,1.})
            k.bolt(at(s,side*.373),d*.138);
    }
    if(px<8.)return;
    for(double s:{.175,.825}){
        Vec2d pt=at(s,.12);
        k.bar(pt-axis*(.19*d),pt+axis*(.19*d),.23*d,.79);
        for(double offset:{-.14,.14}){
            auto mid=pt+axis*(offset*d);
            k.bar(mid-axis*(.022*d),mid+axis*(.022*d),.28*d,1.);
        }
    }
}

void heavy_truss(const PartPainter& p,const std::vector<TrussBeam>& beams,
                 bool detail,Vec2d light,double sun,const TrussIntervals& owned){
    const Steelwork k{p,.20+.80*sun,light};
    const double rack=beams.back().width,u=rack*.59,px=u*p.scale;
    const bool fine=detail&&px>4.5;
    // Keep the per-part mesh below the renderer limit even on the 108 m
    // frame. Small stays have a slim profile, only chords get the full web.
    for(auto layer:{TrussRole::Stay,TrussRole::Brace,TrussRole::Stringer,TrussRole::Rail,
                    TrussRole::Crossbar,TrussRole::Socket,TrussRole::Spine}){
        for(const auto& b:beams)if(b.role==layer){
            const auto& spans=owned[size_t(&b-beams.data())];
            if(spans.empty())continue;
            const auto start=p.builder->vertices.size();
            auto v=b.b-b.a;
            const double d=b.width;
            if(layer==TrussRole::Stay){
                truss_stay(k,b,detail);
            }else if(layer==TrussRole::Brace){
                if(d*p.scale<2.7)girder_member(p,b,false,light,sun);
                else k.bar(b.a,b.b,d,.86,.04,d>.31);
                if(fine&&v.length()>9.*d){
                    const double t=std::min(.155,2.35*d/v.length());
                    for(double sign:{-1.,1.}){
                        auto pt=sign>0?b.a:b.b;
                        auto step=v*(sign*t);
                        k.bar(pt+step*.42,pt+step*1.58,d*1.16,.58,0.,true);
                        k.bar(pt+step*1.39,pt+step*1.57,d*1.2,.98);
                    }
                }
            }else if(layer==TrussRole::Stringer){
                k.bar(b.a,b.b,d,.84,0.,true);
                if(fine)k.bar(b.a,b.b,.212*d,.63,.25);
            }else{
                girder_member(p,b,detail,light,sun);
                if(detail&&(layer==TrussRole::Rail||layer==TrussRole::Spine))
                    truss_raceway(k,b,layer==TrussRole::Spine);
                if(detail&&(layer==TrussRole::Crossbar||layer==TrussRole::Socket)){
                    for(auto tip:{b.a,b.b})truss_riser(k,{tip.x,0},tip,d,layer==TrussRole::Socket);
                }
            }
            cut_member_surface(p,b,spans,start,sun,detail);
            if(p.builder->rejected)return;
        }
    }
    if(!fine)return;
    for(const auto& post:beams){
        bool seat=post.role==TrussRole::Socket;
        if(!seat&&post.role!=TrussRole::Crossbar)continue;
        const size_t post_id=size_t(&post-beams.data());
        if(owned[post_id].empty())continue;
        auto on_post=[&](double y){
            return truss_joint_present(owned,post_id,(y-post.a.y)/(post.b.y-post.a.y));
        };
        const double x=post.a.x,d=post.width;
        const double inward=x<0?1.:-1.;
        // Four-bolt end covers and secondary doubler plates at each web.
        // Inset the outer cover to stay inside the mounting envelope.
        for(const auto& chord:beams){
            const bool outer=chord.role==TrussRole::Rail;
            if(!outer&&chord.role!=TrussRole::Stringer)continue;
            const double t=(x-chord.a.x)/(chord.b.x-chord.a.x);
            if(!truss_joint_present(owned,size_t(&chord-beams.data()),t))continue;
            auto c=chord.a+(chord.b-chord.a)*t;
            if(!on_post(c.y))continue;
            const double span=outer?1.64*u:.82*u;
            const double high=(outer?.96:.57)*u;
            if(seat)c.x+=inward*(span-.92*d)*.5;
            if(outer){
                c.y+=(c.y<0?1.:-1.)*.167*u;
                // At the small end of a reducer move the shoe towards the
                // outside, following the inclined longeron.
                const auto slope=(chord.b.y-chord.a.y)/(chord.b.x-chord.a.x);
                c.y+=slope*(c.x-x);
            }
            k.shoe(c,span,high,.40);
            k.shoe(c,.91*span,.84*high,.91);
            for(double dx:{-.307,.307}){
                for(double dy:{-.22,.22})
                    k.bolt(c+Vec2d{dx*span,dy*high},.245*high);
            }
            if(px>8.)k.bar(c-Vec2d{0,.31*high},c+Vec2d{0,.31*high},span*.132,.70,.10,true);
        }
        // The conduit sweeps around the feed unions and enters a bolted
        // distribution box. The end frames use a smaller, flush connector.
        const auto& spine=beams.back();
        if(!on_post(0.)||!truss_joint_present(owned,beams.size()-1,(x-spine.a.x)/(spine.b.x-spine.a.x)))continue;
        double center=seat?x+inward*.198*rack:x;
        const double body=seat?.66*rack:1.12*rack;
        k.shoe({center,0},body,.89*rack,.4);
        for(double sign:{-1.,1.}){
            const double at=center+sign*.39*body;
            k.bar({at,-.41*rack},{at,.41*rack},.155*body,.90,0.,true);
            for(double side:{-1.,1.})k.bolt({at,side*.35*rack},.105*rack);
            Vec2d off{sign*body*.24,0};
            Vec2d tap{center,.194*rack};
            k.bar(tap+off*.72,tap+off*1.31,.37*rack,.90,.17);
        }
        k.bar({center-.178*body,.194*rack},{center+.178*body,.194*rack},.25*rack,1.01);
        k.shoe({center,-.165*rack},.55*body,.342*rack,.80);
        for(double side:{-1.,1.})k.bolt({center+.19*body*side,-.16*rack},.098*rack);
        if(seat||px<7.)continue;
        // A pair of service loops terminate on the pipe union, then turn up
        // the post. The two runs have different bend radii and strap lengths.
        for(double side:{-1.,1.}){
            if(!on_post(.965*rack*side))continue;
            auto at=[&](double a,double b){return Vec2d{x+side*a*rack,side*b*rack};};
            k.bar(at(.115,.94),at(.115,.52),.086*rack,.74,.65);
            k.bar(at(.115,.52),at(.226,.35),.086*rack,.74,.65);
            k.bar(at(.226,.35),at(.226,.22),.086*rack,.74,.65);
            k.bar(at(.115,.75),at(.115,.82),.127*rack,1.);
            k.bar(at(.115,.52),at(.115,.58),.127*rack,1.);
            k.shoe(at(.0,.965),.286*rack,.232*rack,.92);
            k.bolt(at(.0,.965),.121*rack);
        }
    }
}
