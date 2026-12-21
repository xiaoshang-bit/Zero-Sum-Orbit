struct FrameRimSource {
    PartMesh outline;
    std::vector<std::vector<Vec2d>> holes;
};
// Match the rolled lip to the actual opening. The exposed hole remains
// transparent. A timed mesh is tinted at submission so cooling does not
// invalidate the material cache or depend on the frame rate.
void plate_fracture_art(CachedPartMesh& entry,PartPainter painter,const PartMesh& support,
                        const Json& part,double sun,const FrameRimSource& source) {
    if(support.vertices.empty()||source.holes.empty())return;
    const auto& holes=source.holes;
    PartMesh cold;
    std::map<double,PartMesh> hot;
    // Repeated nearest-hit queries use compact records instead of decoding
    // the same JSON for every opening in the hull.
    struct Contact {Vec2d center;double radius;const Json* hit;};
    std::vector<Contact> contacts;
    if(auto sites=part.find("cppImpactSites");sites!=part.end()){
        contacts.reserve(sites->size());
        for(const auto& hit:*sites)
            contacts.push_back({{number(hit,"x"),number(hit,"y")*painter.reflection},number(hit,"radiusM"),&hit});
    }
    const double illumination=.28+.72*sun;
    for(auto& hole:holes){
        Vec2d center{};
        for(auto q:hole)center=center+q;
        center=center/double(hole.size());
        double radius=0.;
        for(auto q:hole)radius+=(q-center).length();
        radius/=hole.size();
        if(radius*painter.scale<.52||cold.vertices.size()+3200>size_t(cold.vertex_limit))continue;
        const Json* site=nullptr;
        double nearest=INFINITY;
        if(cold.vertices.capacity()==0){
            const size_t capacity=std::min(size_t(cold.vertex_limit),holes.size()*780);
            cold.vertices.reserve(capacity);cold.colors.reserve(capacity);
        }
        for(const auto& contact:contacts){
            const double distance=(contact.center-center).length();
            if(distance<nearest&&distance<=radius*1.25+contact.radius){site=contact.hit;nearest=distance;}
        }
        const bool melt=site&&text(*site,"kind")=="laser";
        const double stamp=site?number(*site,"timeS",-1000.):-1000.;
        const double phase=center.x*24.+center.y*11.;
        const bool fine=radius*painter.scale>5;
        const double localHeat=site?std::clamp((number(*site,"temperatureK",285)-285.)/1200.,0.,1.):0.;
        const double work=site?std::max(0.,number(*site,"incidentJ")):0.;
        const double brightness=std::max(localHeat,work/(work+1300.));
        const double skew=phase*.37;
        // Time and locality are recorded on the original material. Old
        // records without a timestamp retain a fully cold metallic lip.
        PartMesh* glow=stamp>=0.?&hot[stamp]:nullptr;
        if(glow&&glow->vertices.capacity()==0){
            const auto capacity=hole.size()*(fine?5:2)*24;
            glow->vertices.reserve(capacity);glow->colors.reserve(capacity);
        }
        auto steel=[&](double v,double a=1.){
            const float l=float(illumination*v);
            return Color(l*.946f,l*.969f,l,float(a));
        };
        for(size_t i=0;i<hole.size();++i){
            const Vec2d v=hole[i],w=hole[(i+1)%hole.size()];
            const int steps=fine?5:2;
            for(int j=0;j<steps;++j){
                const auto a=v+(w-v)*(double(j)/steps),b=v+(w-v)*(double(j+1)/steps);
                const double t=std::atan2(a.y-center.y,a.x-center.x),u=std::atan2(b.y-center.y,b.x-center.x);
                auto variation=[&](double f){
                    return .5+.28*std::cos(7*f+phase)+.22*std::sin(17*f-phase*1.25);
                };
                const double k=variation(t),l=variation(u);
                auto pt=[&](Vec2d q,double f){return painter.point(q+(q-center)*f);};
                auto band=[&](PartMesh& mesh,double start,double end,double warp,Color ca,Color cb){
                    mesh.quad(pt(a,start*(1.+warp*k)),pt(b,start*(1.+warp*l)),
                              pt(b,end*(1.+warp*l)),pt(a,end*(1.+warp*k)),ca,ca,cb,cb);
                };
                const double facet=.34+.29*std::sin(t+.7)+.24*k;
                const auto fold=[&](double q){
                    const double split=melt?0.:.053*std::sin(17.*q-phase)+.041*std::cos(31.*q+phase);
                    return -.14-.093*std::sin(q+skew)+split;
                };
                const double back=std::max(0.,-std::sin(t+skew));
                const double facing=.24+.7*back+.06*k;
                const auto lip0=fold(t),lip1=fold(u);
                const auto oxide=Color(.085,.059,.049,.75);
                cold.quad(pt(a,lip0),pt(b,lip1),pt(b,.057),pt(a,.057),
                          steel(.031),steel(.031),steel(.07+.34*facing),steel(.093+.22*facing));
                band(cold,0.,.63,.64,steel(.052,.89),steel(.095,0.));
                band(cold,.16,.31,.58,oxide,steel(.075,0.));
                const auto h0=.045+.13*k,h1=.045+.13*l;
                cold.quad(pt(a,-.008),pt(b,-.008),pt(b,h1),pt(a,h0),
                          steel(.045),steel(.041),steel(.09+facet*.89),steel(.065+facet*.76));
                cold.quad(pt(a,h0),pt(b,h1),pt(b,h1+.034),pt(a,h0+.027),
                          steel(facet*1.23),steel(facet*.74),steel(.126,.81),steel(.25,.68));
                if(fine&&!melt&&k>.771&&l<.62){
                    const auto middle=pt((a+b)*.5,.32+.32*l);
                    const auto tip=painter.point(a+(a-center)*(.55+.38*l)+(b-a)*(.44*k));
                    auto lip=pt(a,.17);
                    cold.line(lip,middle,steel(.045,.93),std::clamp(.043*radius*painter.scale,.63,1.9));
                    cold.line(middle,tip,steel(.07,.68),std::clamp(.016*radius*painter.scale,.42,1.3));
                }
                if(glow&&glow->vertices.size()+40<size_t(glow->vertex_limit)){
                    const float h=float(brightness*(.41+.54*back+.28*k));
                    const auto edge=Color(1.,.32+.48*facing,.014+.21*facing,std::min(1.f,h*1.53f));
                    const auto dark=Color(.76,.077,.004,.90*h);
                    glow->quad(pt(a,lip0),pt(b,lip1),pt(b,.05),pt(a,.05),
                               dark,dark,edge,edge);
                    band(*glow,0.,1.85,.14,Color(1.,.37,.051,.48*h),Color(1.,.28,.011,0.));
                    glow->quad(pt(a,-.011),pt(b,-.011),pt(b,h1),pt(a,h0),
                               edge,edge,Color(1.,.51,.02,h*l),Color(1.,.42,.027,h*k));
                    band(*glow,.09,.53,.29,Color(1.,.32,.005,.66*h),Color(1.,.16,.009,0.));
                    if(fine&&k>.68&&l<.65){
                        glow->line(pt(a,.017),pt(a,.24+.27*l),Color(1.,.61,.086,.80*h),1.19);
                    }
                }
            }
        }
    }
    // Clip to the unbroken outline. Re-unioning the subdivided armor mesh
    // after cuts can lose the entire surface to subpixel slivers at the rim.
    const auto& outline=source.outline;
    // The outline consists of non-overlapping axial half-strips. Reuse
    // these triangles for both hot and cold lips instead of rebuilding
    // a polygon Boolean/ear-clip job for every tiny paint triangle.
    std::vector<moonflight::visual::ShadowTriangle> faces;
    faces.reserve(outline.vertices.size()/3);
    for(size_t i=0;i+2<outline.vertices.size();i+=3){
        const auto a=outline.vertices[i],b=outline.vertices[i+1],c=outline.vertices[i+2];
        faces.push_back({{{a.x,a.y},{b.x,b.y},{c.x,c.y}}});
    }
    auto clipped=[&](const PartMesh& mesh){
        PartMesh trimmed;
        if(!clip_marks_to_faces(mesh,faces,trimmed))trimmed=clip_surface_marks(mesh,{&outline});
        entry.rim_bytes+=trimmed.vertices.size()*sizeof(float)*14;
        return trimmed.finish();
    };
    entry.rims=clipped(cold);
    for(const auto& item:hot){
        auto mesh=clipped(item.second);
        if(mesh.is_valid())entry.hot_rims.push_back({item.first,mesh});
    }
}
