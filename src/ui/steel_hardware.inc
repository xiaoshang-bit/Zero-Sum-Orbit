// Local metres. Flat stock, round tube and bolt heads have independent
// profiles so a long beam never stretches its fasteners. All faces use the
// owning part's damage attenuation; trusses also supply their own lighting.
struct Steelwork {
    const PartPainter& p;
    double exposure=1.;
    Vec2d light{.35,.94};
    Color steel(double v,double warm=0.) const {
        const float c=float(v*exposure);
        return rgba(c*float(.956+.13*warm),c*float(.985-.09*warm),c*float(1.-.34*warm));
    }
    void flat(Vec2d a,Vec2d b,double width,double value,double warmth=0.) const {
        p.line(a,b,steel(value,warmth),width*p.scale);
    }
    void bar(Vec2d a,Vec2d b,double width,double brightness=1.,double warm=0.,bool channel=false)const{
        auto v=b-a;
        const double len=v.length(),px=width*p.scale;
        if(len<=1e-7||px<.28)return;
        if(px<2.1){flat(a,b,width,.53*brightness,warm);return;}
        const Vec2d n=Vec2d{-v.y,v.x}/len;
        const auto r=n*(width*.5);
        const double key=n.dot(light)*.20;
        auto band=[&](double lo,double hi,double x,double y){
            auto c=p.shade(steel(brightness*x,warm)),d=p.shade(steel(brightness*y,warm));
            p.builder->quad(p.point(a+r*lo),p.point(b+r*lo),p.point(b+r*hi),p.point(a+r*hi),c,c,d,d);
        };
        if(channel&&px>=4.5){
            band(-1,-.84,.22,.69-key*.45);
            band(-.84,-.67,.71,.37);
            band(-.67,-.48,.16,.33);
            band(-.48,.58,.35,.43);
            band(.58,.73,.21,.33);
            band(.73,.88,.72,.81+key*.35);
            band(.88,1.,.65,.27);
        }else{
            const double crown=px>=9.?.088:.26;
            band(-1,key-crown-.23,.13,.45);
            band(key-crown-.23,key-crown,.45,.68);
            band(key-crown,key+crown,.68,.91);
            band(key+crown,key+crown+.20,.91,.49);
            band(key+crown+.20,1.,.49,.16);
        }
    }
    // Forged plate with trimmed corners. One gradient across the web and
    // two rolled edges instead of a white outline around every fitting.
    void shoe(Vec2d c,double w,double h,double value)const{
        const double r=std::min(w,h)*.17, x=w*.5,y=h*.5;
        auto row=[&](double a,double b,double l,double m,double v,double u){
            auto s=p.shade(steel(v*value)),t=p.shade(steel(u*value));
            p.builder->quad(p.point(c+Vec2d{-l,a}),p.point(c+Vec2d{l,a}),p.point(c+Vec2d{m,b}),p.point(c+Vec2d{-m,b}),s,s,t,t);
        };
        row(-y,-y+r,x-r,x,.16,.36);
        row(-y+r,y-r,x,x,.42,.65);
        row(y-r,y,x,x-r,.77,.48);
    }
    void bolt(Vec2d c,double diameter,double v=1.)const{
        const double px=diameter*p.scale,r=.5*diameter;
        if(px<1.)return;
        const auto e=Vec2d{r,0};
        if(px<3.3){
            flat(c-e,c+e,diameter,.16*v);
            if(px>1.8)flat(c-e*.53,c+e*.53,r,.78*v);
            return;
        }
        // Ring seat plus a six-sided head. Use independent radii even on
        // the edge of a cylindrical band.
        const auto disk=[&](Vec2d pos,double radius,double low,double high){
            const Vec2d x{radius,0},a{radius*.5,radius*.8660254},b{-a.x,a.y};
            auto dark=p.shade(steel(low*v)),bright=p.shade(steel(high*v));
            auto mid=dark.lerp(bright,.53f);
            p.builder->quad(p.point(pos-a),p.point(pos-b),p.point(pos+x),p.point(pos-x),dark,dark,mid,mid);
            p.builder->quad(p.point(pos-x),p.point(pos+x),p.point(pos+a),p.point(pos+b),mid,mid,bright,bright);
        };
        if(px>6)disk(c,r,.57,.17);
        disk(c,r*.87,.16,.08);
        disk(c,r*.59,.45,.94);
        if(px>10.)disk(c,r*.28,.12,.29);
    }
};
