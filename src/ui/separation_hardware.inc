// The complete joint uses the exact same two halves as the separated hulls.
// Each collar is drawn from the split at x=0 out to its hull flange.
void separation_collar_half(const PartPainter& p,double w,double h,bool detail){
    const bool compact=h<2.,box=h>4.;
    const double d=.5*w,r=h*.5;
    const Steelwork kit{p};
    // Roll the broad shell highlight around the cylinder. Longitudinal bands
    // share the same falloff at the silhouette, including when split.
    auto coat=[&](double x0,double x1,double v0,double v1,double warm=0.){
        constexpr double y[]={-1,-.91,-.72,-.34,-.08,.13,.32,.67,.90,1.};
        constexpr double f[]={.19,.41,.62,.81,.96,1.19,.91,.67,.41,.17};
        auto tone=[&](int i,double t){return p.shade(kit.steel(t*f[i],warm));};
        for(int i=1;i<10;++i){
            double a=r*y[i-1],b=r*y[i];
            p.builder->quad(p.point({x0*d,a}),p.point({x1*d,a}),p.point({x1*d,b}),p.point({x0*d,b}),
                            tone(i-1,v0),tone(i-1,v1),tone(i,v1),tone(i,v0));
        }
    };
    coat(0,1,.108,.24);
    coat(.033,.128,.36,.67);
    coat(.128,.177,.70,.32);
    coat(.209,.773,compact?.61:box?.385:.43,compact?.47:box?.26:.37);
    coat(.804,.884,.37,.68);
    coat(.884,1.,.73,.26);
    if(!detail||p.scale*d<3.)return;
    coat(.024,.047,.18,.57);
    coat(.742,.784,.33,.59);
    const int stations=compact?5:box?(h>7.?17:13):9;
    const double pitch=PI/stations;
    // Shell panels between the clamp stations. The L has triangular ribs
    // on a recessed drum with a separate outer bolt circle.
    auto latitude=[&](double i){return r*.993*std::sin(-.5*PI+pitch*i);};
    for(int i=0;i<stations;++i){
        double a=latitude(i),b=latitude(i+1),m=(a+b)*.5;
        double v=.34+.66*std::sin(pitch*(i+.5));
        if((b-a)*p.scale<2.)continue;
        if(!compact){
            kit.flat({.18*d,a},{.8*d,a},d*.024,.14*v);
            kit.flat({.2*d,a+.026*d},{.75*d,a+.026*d},d*.014,.66*v);
        }
        if(box&&(b-a)>.46*d){
            auto foot=Vec2d{.699*d,m};
            for(double y:{a,b})kit.bar({.24*d,y},foot,d*.093,v);
            kit.shoe(foot,d*.18,d*.255,v*.85);
            kit.bolt(foot,d*.125,v);
        }
    }
    // Loom in an inset race. Keep unpainted aluminium on the other edge.
    coat(.235,.286,.31,.62,.76);
    if(!compact)coat(.313,.348,.53,.19);
    if(box)coat(.895,.949,.34,.21);
    for(int i=0;i<stations;++i){
        double cy=latitude(i+.5),pitch_y=latitude(i+1)-latitude(i);
        double v=.25+.75*std::sin(pitch*(i+.5));
        double b=std::min(pitch_y*.76,(compact?.73:box?.466:.59)*d);
        if(b*p.scale<1.)continue;
        if(compact){
            kit.shoe({.315*d,cy},.55*d,b,v);
            kit.bar({.18*d,cy},{.552*d,cy},.41*b,1.03*v);
            kit.bolt({.735*d,cy},std::min(.20*d,.37*b),v);
        }else{
            // Matched clamping shoes, split at the dark central seal.
            double x=(box?.414:.664)*d;
            kit.shoe({.53*x,cy},x,b*1.16,.48*v);
            kit.shoe({.53*x,cy},x*.94,b,.94*v);
            kit.bar({.083*d,cy},{x,cy},b*.26,v*.78);
            if(!box){
                for(double t:{-.255,.255})kit.bolt({x*.8,cy+t*b},.29*b,v);
                kit.bolt({x*.31,cy},.39*b,v);
            }else{
                for(double t:{-.26,.26})for(double c:{.13,.316})
                    kit.bolt({d*c,cy+t*b},std::min(.126*d,b*.32),v);
            }
            const double edges=box?.125:0.;
            for(double k:{-1.,1.}){
                kit.bolt({.878*d,cy+k*edges*b*2.},std::min(.126*d,.30*b),v);
                if(!box)break;
            }
        }
    }
}
void separation_saddle_half(const PartPainter& p,double w,double h,bool detail){
    const Steelwork kit{p};
    const auto members=saddle_members(w,h);
    const auto& bed=members.front();
    const double gauge=bed.gauge,y=bed.a.y;
    const bool large=four_lock_saddle(w),medium=w>2.&&w<3.,fine=detail&&gauge*p.scale>4;
    for(auto role:{SaddleRole::Knee,SaddleRole::Bed,SaddleRole::Lock,SaddleRole::Foot}){
        for(const auto& b:members)if(b.role==role){
            double x=b.a.x,d=b.gauge;
            if(role==SaddleRole::Lock){
                const double top=b.b.y;
                kit.bar(b.a,b.b,d,.50);
                kit.bar({x,.014*h},{x,top*.93},d*.84,.93,!large?.15:0.,medium);
                if(!detail)continue;
                if(large)for(double s:{-1.,1.})
                    kit.bar({x+s*.306*d,h*.074},{x+s*.306*d,top},.155*d,.93);
                for(double k:{.19,.81}){
                    kit.bar({x,k*top-.067*top},{x,k*top+.067*top},d,.99);
                    kit.bar({x,k*top-.019*top},{x,k*top+.006*top},d,.29);
                }
                if(!medium&&!large)kit.bar({x,.016*h},{x,h*.088},d,1.);
                kit.shoe({x,top+.076*gauge},.99*d,.90*gauge,.84);
                for(double k:{-.28,.28})kit.bolt({x+k*d,top+.076*gauge},.28*gauge);
            }else if(role==SaddleRole::Foot){
                kit.flat(b.a,b.b,d,.14);
                kit.bar({x-d*.5,.048*h},{x+d*.5,.048*h},.075*h,.92,0.,true);
                if(fine){
                    for(double s:{-1.,1.}){
                        for(double t:{.205,.405})kit.bolt({x+s*t*d,.048*h},.044*h);
                    }
                    kit.shoe({x,.048*h},.16*d,.06*h,.88);
                }
            }else if(role==SaddleRole::Knee){
                kit.bar(b.a,b.b,d,.81,0.,large);
                if(fine){
                    Vec2d v=b.b-b.a;
                    kit.bar(b.a+v*.76,b.a+v*.925,d*1.13,.94);
                    kit.bolt(b.b,.47*d);
                }
            }else kit.bar(b.a,b.b,d,.94,0.,true);
        }
    }
    if(!fine)return;
    // Paired feed and return on L. Shorter saddles carry a single harness.
    for(double s:{-1.,1.}){
        kit.bar({-.455*w,y+s*.144*gauge},{.455*w,y+s*.144*gauge},gauge*.163,s<0?.72:.90,s<0?.76:.06);
        if(!large)break;
    }
    const int shoes=large?13:medium?9:5;
    for(int i=0;i<shoes;++i){
        double x=.958*w*(double(i)/(shoes-1)-.5);
        kit.shoe({x,y},.59*gauge,.88*gauge,.78);
        for(double s:{-1.,1.})kit.bolt({x,y+s*.197*gauge},.283*gauge);
    }
}
