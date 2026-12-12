// Presentation of the existing energy-limited ejecta. No physical particle,
// position, velocity, temperature or target inventory is changed here.
enum class ImpactChipKind {metal,brittle,laminate};
struct ImpactMaterial {
    ImpactChipKind kind=ImpactChipKind::metal;
    std::string family="aluminum";
    double density=2700,heat_capacity=650,emissivity=.7;
    Color cold=Color(.43,.48,.52),edge=Color(.83,.88,.91);
};
ImpactMaterial impact_material_family(std::string family,double density=0){
    ImpactMaterial m;m.family=family;
    if(family=="ceramic"){m.kind=ImpactChipKind::brittle;m.density=3200;m.heat_capacity=750;m.emissivity=.82;m.cold=Color(.47,.49,.48);m.edge=Color(.73,.75,.72);}
    else if(family=="composite"){m.kind=ImpactChipKind::laminate;m.density=1600;m.heat_capacity=800;m.emissivity=.86;m.cold=Color(.105,.13,.145);m.edge=Color(.33,.37,.39);}
    else if(family=="polymer"||family=="wood"){m.kind=ImpactChipKind::laminate;m.density=1000;m.heat_capacity=1400;m.emissivity=.9;m.cold=Color(.23,.25,.24);m.edge=Color(.43,.46,.43);}
    else if(family=="copper"){m.density=8900;m.heat_capacity=385;m.emissivity=.55;m.cold=Color(.36,.20,.105);m.edge=Color(.74,.45,.25);}
    else if(family=="steel"||family=="nickel"||family=="niobium"||family=="titanium"){m.density=family=="titanium"?4500:family=="niobium"?8570:7900;m.heat_capacity=family=="niobium"?265:500;m.emissivity=.65;m.cold=Color(.30,.35,.39);m.edge=Color(.67,.73,.78);}
    else {m.family="aluminum";m.heat_capacity=900;}
    if(std::isfinite(density)&&density>=100&&density<=30000)m.density=density;
    return m;
}
ImpactMaterial impact_material(const Catalog& catalog,const Json& part,const Json& definition){
    std::string material=text(part,"plateMaterialId",text(part,"materialId"));
    const auto armor=part.find("armor");if(armor!=part.end()&&armor->is_array()&&!armor->empty())material=text(armor->back(),"materialId",material);
    if(auto found=catalog.materials.find(material);found!=catalog.materials.end())return impact_material_family(text(*found,"family","aluminum"),number(*found,"densityKgM3"));
    const auto finish=text(part,"tankMaterial",text(part,"crewFinish",text(part,"tankFinish")));
    if(finish.find("carbon")!=std::string::npos)return impact_material_family("composite");
    if(finish=="sic")return impact_material_family("ceramic",3210);
    if(finish=="hdpe")return impact_material_family("polymer",949);
    const auto radiator=text(part,"radiatorMaterialId",text(definition,"radiatorMaterialId"));
    if(radiator=="graphite-copper"||radiator=="graphene-tube")return impact_material_family("composite");
    if(radiator=="nb-zr")return impact_material_family("niobium");
    if(number(definition,"peakPowerW")>0)return impact_material_family("ceramic",2330);
    return impact_material_family(text(definition,"category")=="engine"||text(definition,"category")=="rcs"?"steel":"aluminum");
}
double impact_fleck_temperature(double initial,double radius,double age,const ImpactMaterial& material){
    if(!std::isfinite(initial)||!std::isfinite(radius)||!std::isfinite(age))return 285.;
    initial=std::max(285.,initial);constexpr double sigma=5.670374419e-8;
    const double thermal_radius=std::max(.04,radius*10.);
    const double loss=9*material.emissivity*sigma*std::max(0.,age)/(material.density*thermal_radius*material.heat_capacity);
    return std::clamp(std::pow(std::pow(initial,-3)+loss,-1./3),285.,initial);
}
struct ImpactFleckVisual {
    Color body,edge;Vector2 trail;
    ThermalEmission emission;
    double angle=0,temperature=285;
    float radius=.7f,width=.6f;
    bool visible=false,streak=false;
};
ImpactFleckVisual impact_fleck_visual(const ImpactEjectaParticle& particle,const ImpactMaterial& material,double age,double scale,Vector2 velocity,uint32_t seed){
    ImpactFleckVisual out;
    if(!std::isfinite(age)||!std::isfinite(scale)||scale<=0||age<0||!std::isfinite(particle.lifetime_s)||age>=particle.lifetime_s||particle.lifetime_s<=0||!std::isfinite(particle.radius_m)||particle.radius_m<=0||!std::isfinite(particle.temperature_k)||!std::isfinite(velocity.x)||!std::isfinite(velocity.y))return out;
    out.visible=true;out.temperature=impact_fleck_temperature(particle.temperature_k,particle.radius_m,age,material);out.emission=thermal_emission(out.temperature,material.emissivity);
    out.angle=random(seed+19)*2*PI+age*(18+random(seed+23)*75);const double glint=std::pow(std::abs(std::cos(out.angle)),10),fade=std::pow(1-age/particle.lifetime_s,1.4);
    out.body=material.cold.lerp(material.edge,float(material.kind==ImpactChipKind::metal?.12+.35*glint:.14));out.edge=material.edge;
    if(out.emission.visible){auto heat=Color(float(out.emission.rgb[0]),float(out.emission.rgb[1]),float(out.emission.rgb[2]));out.body=heat;out.edge=heat.lerp(material.edge,float(.12*glint));}
    out.body.a=float(fade*(out.emission.visible?.48+.48*out.emission.intensity:.62));out.edge.a=out.body.a*float(material.kind==ImpactChipKind::metal?.65+.30*glint:.65);
    out.radius=float(std::clamp(particle.radius_m*scale*1.8,out.emission.visible?1.05:.65,out.emission.visible?3.2:2.6));out.width=float(std::clamp(particle.radius_m*scale*1.3,out.emission.visible?.7:.5,1.7));
    out.streak=out.emission.visible&&material.kind==ImpactChipKind::metal&&age<.45&&velocity.length()>.15f;
    out.trail=velocity*float(.0020+.0040*std::exp(-age/.12));return out;
}
bool draw_impact_fleck(EffectBatch& batch,Vector2 at,const ImpactFleckVisual& visual,const char* kind){
    if(!visual.visible||visual.body.a<.002||!reserve_particle(batch.view,at))return false;
    count(batch.view,kind);count(batch.view,visual.emission.visible?"hotImpactFlecks":"coldImpactChips");
    if(visual.streak){auto direction=visual.trail.normalized(),side=Vector2(-direction.y,direction.x);const float length=std::clamp(visual.trail.length(),.8f,12.f),half=visual.width*.5f;auto tail=at-direction*length;Color fade=visual.body,none=visual.body;fade.a*=.05f;none.a=0;
        batch.quad(tail-side*half,at-side*half,at+side*half,tail+side*half,fade,visual.body,visual.body,fade);
        batch.quad(tail-side*(half+.5f),at-side*(half+.5f),at+side*(half+.5f),tail+side*(half+.5f),none,Color(visual.body.r,visual.body.g,visual.body.b,visual.body.a*.22f),Color(visual.body.r,visual.body.g,visual.body.b,visual.body.a*.22f),none);count(batch.view,"impactMetalStreaks");
    }
    const Vector2 axis(float(std::cos(visual.angle)),float(std::sin(visual.angle))),normal(-axis.y,axis.x);const float r=visual.radius;
    auto a=at-axis*r+normal*(r*.12f),b=at-axis*(r*.25f)-normal*(r*.64f),c=at+axis*(r*.86f)-normal*(r*.24f),d=at+axis*(r*.48f)+normal*(r*.76f);Color dark=visual.body;dark.r*=.48f;dark.g*=.48f;dark.b*=.48f;
    batch.quad(a,b,c,d,dark,visual.edge,visual.body,dark);return true;
}
struct ImpactFlashVisual {Vector2 tangent=Vector2(1,0);Color color;float along=0,across=0;bool visible=false;};
ImpactFlashVisual impact_flash_visual(const Json& site,double energy,double age,double scale,const ThermalEmission& hottest){
    ImpactFlashVisual out;if(!std::isfinite(age)||!std::isfinite(scale)||!std::isfinite(energy)||age<0||scale<=0||energy<=0||!hottest.visible)return out;
    const double life=.015+.025*std::tanh(std::sqrt(energy)*.01);if(age>=life)return out;
    auto n=site.value("normalLocal",Json::object());Vec2d normal{number(n,"x",1),number(n,"y")};const double length=normal.length();normal=std::isfinite(length)&&length>1e-10?normal/length:Vec2d{1,0};auto birth=site.value("birthState",Json::object());const double theta=number(birth,"theta");normal=rotate(normal,std::isfinite(theta)?theta:0);out.tangent={float(-normal.y),float(-normal.x)};
    out.along=float(std::clamp((.018+std::sqrt(energy)*.00013)*scale,1.25,28.));out.across=std::max(.7f,out.along*.28f);const double fade=std::pow(1-age/life,2)*std::exp(-age/(life*.30));out.color=Color(float(hottest.rgb[0]),float(hottest.rgb[1]),float(hottest.rgb[2]),float(hottest.intensity*.65*fade));out.visible=out.color.a>=1.f/2048;return out;
}
bool draw_impact_flash(EffectBatch& batch,Vector2 at,const ImpactFlashVisual& flash){
    auto* view=batch.view;if(!flash.visible||!onscreen(view,at,flash.along))return false;particle_limit(view);if(number(view->effect_counts,"glowMeshes")>=glow_limit){count(view,"glowBudgetDropped");return false;}
    const Vector2 tangent=flash.tangent,normal(-tangent.y,tangent.x);constexpr int segments=16;const float radii[]={0,.16f,.45f,1.f},alphas[]={.94f,.32f,.045f,0.f};
    for(int ring=0;ring<3;++ring){Color inner=flash.color,outer=flash.color;inner.a*=alphas[ring];outer.a*=alphas[ring+1];for(int i=0;i<segments;++i){double a=2*PI*i/segments,b=2*PI*(i+1)/segments;auto u=tangent*float(std::cos(a)*flash.along)+normal*float(std::sin(a)*flash.across),v=tangent*float(std::cos(b)*flash.along)+normal*float(std::sin(b)*flash.across);if(!ring)batch.triangle(at,at+u*radii[1],at+v*radii[1],inner,outer,outer);else batch.quad(at+u*radii[ring],at+u*radii[ring+1],at+v*radii[ring+1],at+v*radii[ring],inner,outer,outer,inner);}}
    count(view,"glowMeshes");count(view,"shortImpactFlashes");return true;
}
