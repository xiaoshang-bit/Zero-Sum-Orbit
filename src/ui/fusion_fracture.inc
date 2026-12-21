// Disjoint structural cells are in the original engine's metre coordinates.
// Build their screen-local half planes only on a mesh-cache miss. Clipping
// before the shader payload is unpacked preserves continuous optical UVs on
// both sides of a break, including on mirrored engines.
class FusionMask {
    struct Vertex { Vector2 point; Color payload; };
    struct Edge {
        Vector2 a,b;
        double side(Vector2 q) const {
            return double(b.x-a.x)*(q.y-a.y)-double(b.y-a.y)*(q.x-a.x);
        }
    };
    struct Cell {
        Vector2 lo,hi;
        std::vector<Edge> edges;
        bool contains(Vector2 q) const {
            if(q.x<lo.x||q.y<lo.y||q.x>hi.x||q.y>hi.y)return false;
            for(const auto& e:edges)if(e.side(q)<0.)return false;
            return true;
        }
    };
    std::vector<Cell> cells;
    static std::vector<Cell> project(const FusionRings& rings,const PartPainter& p){
        std::vector<Cell> result;
        result.reserve(rings.size());
        for(const auto& ring:rings){
            if(ring.size()<3)continue;
            Cell cell;
            cell.edges.reserve(ring.size());
            cell.lo=cell.hi=p.point(ring.front());
            Vector2 a=p.point(ring.back());
            double area=0.;
            for(auto q:ring){
                const Vector2 b=p.point(q);
                cell.lo.x=std::min(cell.lo.x,b.x);cell.lo.y=std::min(cell.lo.y,b.y);
                cell.hi.x=std::max(cell.hi.x,b.x);cell.hi.y=std::max(cell.hi.y,b.y);
                area+=double(a.x)*b.y-double(a.y)*b.x;
                if(a!=b)cell.edges.push_back({a,b});
                a=b;
            }
            if(area==0.||cell.edges.size()<3)continue;
            if(area<0.)for(auto& e:cell.edges)std::swap(e.a,e.b);
            result.push_back(std::move(cell));
        }
        return result;
    }
public:
    FusionMask(const FusionRings& rings,const PartPainter& p)
        :cells(project(rings,p)){}
    FusionMask(const Json& part,const Json& def,const PartPainter& p)
        :cells(project(fusion_remaining(part,def),p)){}

    // Apply one intersection per surviving cell. Do not merge neighboring
    // triangles by color: R encodes the parent material and local slope.
    void intersect(const PartMesh& mesh,PartMesh& result) const {
        if(mesh.rejected||mesh.vertices.empty())return;
        result.vertex_limit=std::max(mesh.vertex_limit,PartMesh::max_vertices*16);
        std::vector<Vertex> polygon,output;
        polygon.reserve(16);output.reserve(16);
        for(size_t i=0;i+2<mesh.vertices.size()&&!result.rejected;i+=3){
            const auto point=[&](size_t k){const auto& v=mesh.vertices[i+k];return Vector2(v.x,v.y);};
            const auto a=point(0),b=point(1),c=point(2);
            const Vector2 lo(std::min({a.x,b.x,c.x}),std::min({a.y,b.y,c.y}));
            const Vector2 hi(std::max({a.x,b.x,c.x}),std::max({a.y,b.y,c.y}));
            for(const auto& cell:cells){
                if(lo.x>cell.hi.x||hi.x<cell.lo.x||lo.y>cell.hi.y||hi.y<cell.lo.y)continue;
                bool entire=true,outside=false;
                for(const auto& edge:cell.edges){
                    const int inside=int(edge.side(a)>=0.)+int(edge.side(b)>=0.)+int(edge.side(c)>=0.);
                    if(!inside){outside=true;break;}
                    if(inside!=3)entire=false;
                }
                if(outside)continue;
                if(entire){
                    result.triangle(a,b,c,mesh.colors[i],mesh.colors[i+1],mesh.colors[i+2]);
                    break;
                }
                polygon={{a,mesh.colors[i]},{b,mesh.colors[i+1]},{c,mesh.colors[i+2]}};
                for(const auto& edge:cell.edges){
                    output.clear();
                    Vertex prev=polygon.back();
                    double d0=edge.side(prev.point);
                    for(const auto& next:polygon){
                        const double d1=edge.side(next.point);
                        if((d0<0.&&d1>0.)||(d0>0.&&d1<0.)){
                            const float t=float(d0/(d0-d1));
                            output.push_back({prev.point.lerp(next.point,t),prev.payload.lerp(next.payload,t)});
                        }
                        if(d1>=0.)output.push_back(next);
                        prev=next;
                        d0=d1;
                    }
                    polygon.swap(output);
                    if(polygon.size()<3)break;
                }
                for(size_t k=2;k<polygon.size();++k){
                    const auto& u=polygon[0];const auto& v=polygon[k-1];const auto& w=polygon[k];
                    if((v.point-u.point).cross(w.point-u.point)!=0.)
                        result.triangle(u.point,v.point,w.point,u.payload,v.payload,w.payload);
                }
            }
        }
    }
    void clip(PartMesh& mesh) const {
        if(mesh.rejected||mesh.vertices.empty())return;
        PartMesh result;
        intersect(mesh,result);
        mesh=std::move(result);
    }

    // Only a face with removed metal on its outside gets a dark torn lip
    // and a thin exposed edge. The normal mark pass intersects these lines
    // with real material, leaving the gaps between coils and struts empty.
    void faces(PartMesh& marks,const Json& def,const PartPainter& p,double sun,bool modules) const {
        const auto original=project(fusion_engine_geometry(def),p);
        const auto inside=[](const auto& list,Vector2 q){
            for(const auto& c:list)if(c.contains(q))return true;
            return false;
        };
        for(const auto& cell:cells)for(const auto& e:cell.edges){
            const Vector2 delta=e.b-e.a;
            if(delta.length_squared()<.01f)continue;
            const auto n=Vector2(delta.y,-delta.x).normalized();
            const auto probe=(e.a+e.b)*.5f+n*float(.003*p.scale);
            if(!inside(original,probe)||inside(cells,probe))continue;
            const float light=float((.35+.65*sun)*(.57+.22*n.x-.18*n.y));
            if(modules&&delta.length()>5.&&p.scale>2.){
                // Roll a narrow torn edge back into the surviving material.
                // Keep all facet positions in parent metres between zooms.
                const float lip=float(.10*p.scale);
                const auto inner=n*(-lip);
                const Color shade(.072f,.054f,.046f,.76f),clear(.07f,.06f,.05f,0);
                marks.quad(e.a+inner,e.b+inner,e.b+inner*3.f,e.a+inner*3.f,shade,shade,clear,clear);
                const int count=std::clamp(int(delta.length()/(.44*p.scale)),1,48);
                for(int i=0;i<count;++i){
                    const auto a=e.a+delta*(float(i)/count),b=e.a+delta*(float(i+1)/count);
                    const auto facet=[&](int j){return inner*float(.97+.35*std::sin(19.73*j+3.)+.20*std::sin(8.72*j));};
                    const float v=light*float(.72+.21*std::cos(i*7.32));
                    const Color steel(v,.975f*v,.92f*v,.94f);
                    marks.quad(a,b,b+facet(i+1),a+facet(i),shade,shade,steel,steel);
                }
                marks.line(e.a,e.b,Color(light,light*.96f,light*.89f,.88f),std::max(.5,.026*p.scale));
                continue;
            }
            marks.line(e.a,e.b,Color(.047,.038,.034,.87),std::max(1.,.14*p.scale));
            marks.line(e.a,e.b,Color(light,light*.96f,light*.89f,.93),std::max(.5,.044*p.scale));
        }
    }
};

// The authored metal has more detail than the collision faces. Intersect
// it once per design and detail tier, before the first piece is submitted.
// Detached parts, mirrored copies and further cuts all reuse these exact
// triangles and material coordinates. No Godot resources live in this cache.
void append_fusion_modules(PartMesh& output,const Json& part,const Json& def,
                           const PartPainter& painter,bool detail,bool thermal){
    struct Template {
        double width=0.,height=0.;
        std::vector<PartMesh> modules;
    };
    static thread_local Template templates[3][2];
    const auto variant=text(def,"fusionVariant");
    auto& cached=templates[variant=="titan"?0:variant=="bronto"?1:2][detail?1:0];
    const auto w=number(def,"width"),h=number(def,"height");
    if(cached.modules.empty()||cached.width!=w||cached.height!=h){
        const auto& modules=fusion_module_cells(def);
        PartMesh stock;
        // All template coordinates are in metres, with +Y down for drawing.
        PartPainter p{&stock,{},1,0,1,1,0};
        const auto tag=[](const NtrVisualVertex& v){
            return Color(float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius));
        };
        for(const auto& t:fusion_visual_triangles(def,detail))
            stock.triangle(p.point(t[0].point),p.point(t[1].point),p.point(t[2].point),tag(t[0]),tag(t[1]),tag(t[2]));
        Template next{w,h,{}};
        next.modules.resize(modules.size());
        for(size_t i=0;i<modules.size();++i)
            FusionMask(modules[i],p).intersect(stock,next.modules[i]);
        cached=std::move(next);
    }
    const auto& mask=part.at("cppFusionModules").get_ref<const std::string&>();
    output.vertex_limit=PartMesh::max_vertices*16;
    const float x=float(painter.scale),y=float(painter.scale*painter.reflection);
    for(size_t i=0;i<mask.size()&&i<cached.modules.size();++i){
        if(mask[i]!='1')continue;
        const auto& m=cached.modules[i];
        if(!output.reserve(int64_t(m.vertices.size())))return;
        for(auto v:m.vertices)output.vertices.push_back({v.x*x,v.y*y,0});
        if(thermal)output.colors.insert(output.colors.end(),m.colors.size(),Color(1,1,1));
        else output.colors.insert(output.colors.end(),m.colors.begin(),m.colors.end());
    }
}

// Scratches and dents don't change a module's collision silhouette. Keep
// them in a small independent layer so a new hit never re-cuts the chamber,
// thermal mesh, shadows or every prior impact. A missing module clips its
// own marks away. Pressurised shell apertures keep the separate liner pass.
constexpr size_t module_mark_limit=8192;
Ref<ArrayMesh> fusion_module_marks(const CachedPartMesh& entry,const Json& part,const Json& def,
                                   double scale,double sun){
    const auto zones=part.find("cppSectionDamage");
    if(zones==part.end()||zones->empty())return {};
    std::string signature;
    const auto visible=[](const Json& zone){
        return engine_section(zone)||(text(zone,"section")=="vessel"&&!flag(zone,"penetrated"));
    };
    for(const auto& zone:*zones){
        if(!visible(zone))continue;
        append_shadow_text(signature,text(zone,"section"));
        append_shadow_text(signature,text(zone,"openingKind"));
        for(const char* key:{"x","y","openingRadiusM"})append_shadow_bits(signature,number(zone,key));
        append_shadow_bits(signature,visual_quantize(number(zone,"damage"),16.));
    }
    if(signature.empty())return {};
    if(signature==entry.module_hits)return entry.module_marks;
    PartMesh impacts;
    const double reflection=flag(part,"mirrored")?-1.:1.;
    const float exposure=float(.31+.69*sun);
    PartPainter p{&impacts,{},1,0,scale,1,0};
    for(const auto& zone:*zones){
        if(!visible(zone))continue;
        const auto t=engine_tear(part,zone);
        if(t.v.length()*scale<.32)continue;
        const auto center=p.point(t.center);
        const Color dark(.028f*exposure,.026f*exposure,.024f*exposure,t.aperture>0.?.94f:.62f);
        const Color oxide=t.melt?Color(.27f,.17f,.105f,.68f):Color(.105f,.082f,.068f,.58f);
        for(int i=0;i<24;i+=2){
            const auto a=p.point(t.edge(i)),b=p.point(t.edge(i+2));
            const float gloss=exposure*float(.48+.32*std::sin(i*PI/12.-.91)+.09*std::cos(t.phase+i*4.1));
            const Color edge(gloss*.95f,gloss*.978f,gloss,.86f);
            impacts.triangle(center,center+a*.69f,center+b*.69f,dark,dark,dark);
            impacts.quad(center+a*.69f,center+b*.69f,center+b*.83f,center+a*.83f,dark,dark,edge,edge);
            impacts.quad(center+a*.83f,center+b*.83f,center+b,center+a,edge,edge,oxide,oxide);
            impacts.quad(center+a,center+b,center+b*1.56f,center+a*1.56f,oxide,oxide,Color(0,0,0,0),Color(0,0,0,0));
        }
    }
    p.reflection=reflection;
    FusionMask(part,def,p).clip(impacts);
    if(impacts.vertices.size()>module_mark_limit){
        // Retain whole triangles. Only the most recent surface marks can
        // spend this budget, never the physical surface or exposed ribs.
        const auto offset=impacts.vertices.size()-(module_mark_limit/3)*3;
        impacts.vertices.erase(impacts.vertices.begin(),impacts.vertices.begin()+offset);
        impacts.colors.erase(impacts.colors.begin(),impacts.colors.begin()+offset);
    }
    entry.module_marks=impacts.finish();
    entry.module_hits=std::move(signature);
    return entry.module_marks;
}
