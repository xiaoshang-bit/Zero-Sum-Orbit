#include "core/fusion_selftest.hpp"
#include "core/simulation.hpp"
#include "core/fusion_structure.hpp"
#include <iostream>
#include <set>
using namespace moonflight;
namespace {
struct Pose { Vec2d o,v; double angle,omega; };
Vec2d cm(const Ship& ship){auto& q=ship.stats.at("com");return {number(q,"x"),number(q,"y")};}
Pose origin(const Ship& ship,const Json& p){
    const auto& s=ship.state;
    auto offset=rotate(Vec2d{number(p,"x"),number(p,"y")}-cm(ship),s.theta);
    return {{s.x*1000.+offset.x,s.y*1000.+offset.y},{s.vx*1000.-s.omega*offset.y,s.vy*1000.+s.omega*offset.x},
            wrap_angle(s.theta+number(p,"angle")),s.omega};
}
Vec2d velocity_at(const Pose& a,Vec2d q){
    auto d=rotate(q,a.angle);return a.v+Vec2d{-a.omega*d.y,a.omega*d.x};
}
Vec2d at(const Pose& a,Vec2d q){return a.o+rotate(q,a.angle);}
void high(Json& j,const char* k,double v){j[k]=std::max(v,number(j,k));}
Json measure(Simulation& sim,const Pose& ref,double initial,bool mirror){
    double total=0,debris=0;int n=0;Json out={{"hulls",sim.ships.size()},{"parts",Json::array()}};
    for(const auto& s:sim.ships){
        total+=number(s.stats,"massKg");
        for(const auto& p:s.parts){
            auto current=origin(s,p);
            auto rings=fusion_remaining(p,sim.catalog->definition(p));
            if(flag(p,"mirrored")!=mirror)out["lostMirror"]=true;
            out["parts"].push_back({{"id",text(p,"id")},{"inert",flag(p,"cppFusionInert")},{"massKg",number(s.stats,"massKg")},{"cells",rings.size()}});
            high(out,"originDriftM",(current.o-ref.o).length());high(out,"originVelocityDriftMS",(current.v-ref.v).length());
            high(out,"omegaChange",std::abs(current.omega-ref.omega));
            for(const auto& r:rings)for(auto q:r){
                if(mirror)q.y=-q.y;
                high(out,"vertexDriftM",(at(current,q)-at(ref,q)).length());
                high(out,"vertexVelocityDriftMS",(velocity_at(current,q)-velocity_at(ref,q)).length());
            }
        }
    }
    for(const auto& f:sim.debris)if(flag(f,"cppFragment")){
        ++n;debris+=number(f,"fragmentMassKg");
        auto state=state_from_json(f.at("s"));
        Vec2d q{number(f,"fragmentOriginX"),number(f,"fragmentOriginY")};
        high(out,"debrisOriginDriftM",(at(ref,q)-Vec2d{state.x*1000.,state.y*1000.}).length());
        high(out,"debrisVelocityDriftMS",(velocity_at(ref,q)-Vec2d{state.vx*1000.,state.vy*1000.}).length());
    }
    out["fragments"]=n;out["hullMassKg"]=total;out["fragmentMassKg"]=debris;out["massDeltaKg"]=total+debris-initial;
    return out;
}
void check(Json& entry,bool ok,const std::string& msg){if(!ok)entry["failures"].push_back(msg);}
void verify(Json& report,Json sampled,std::string key,size_t parts){
    check(report,number(sampled,"hulls")==parts,key+" hull count");
    check(report,!flag(sampled,"lostMirror"),key+" mirror");
    check(report,std::abs(number(sampled,"massDeltaKg"))<1.e-5,key+" mass");
    check(report,number(sampled,"fragments")>0,key+" no fragments");
    check(report,number(sampled,"vertexDriftM")<number(report,"toleranceM")&&number(sampled,"vertexVelocityDriftMS")<1.e-7,key+" pose");
    check(report,number(sampled,"debrisOriginDriftM")<number(report,"toleranceM")&&number(sampled,"debrisVelocityDriftMS")<1.e-7,key+" fragment pose");
    report[key]=sampled;
}
Json shape(Simulation& sim){
    Json out=Json::object();for(const auto& s:sim.ships)for(const auto& p:s.parts)
        out[text(p,"id")]=p.value("cppFusionModules",Json());return out;
}
void large_cut(Catalog& c, const std::string& id,bool mirror,Json& report){
    auto p=c.default_part(id,"p-drive");p["x"]=4.125;p["y"]=-3.625;p["angle"]=mirror?-.721:.721;p["mirrored"]=mirror;
    auto d=c.definition(p);
    auto variant=text(d,"fusionVariant");
    std::cout<<variant<<" modules "<<fusion_module_cells(d).size()<<std::endl;
    report={{"variant",variant},{"mirrored",mirror}};
    Simulation sim(&c);sim.reset({{"name","splitprobe"},{"rootId","p-drive"},{"parts",Json::array({p})}},false);
    auto& body=*sim.player();
    body.state.theta=mirror?1.09:-.946;body.state.omega=mirror?-.271:.239;
    body.state.x=6628.5;body.state.y=865.;body.state.vx=1.347;body.state.vy=-7.553;
    const auto ref=origin(body,body.parts.at(0));const double initial=number(body.stats,"massKg");
    const double r=.38*number(d,"width");
    auto& part=body.parts.at(0);
    check(report,cut_fusion_structure(part,d,{0.,0.},r),"radius probe missed");
    auto removed=text(part,"cppFusionEjecta");
    report["cutCells"]=std::count(removed.begin(),removed.end(),'1');report["radiusM"]=r;
    check(report,number(report,"cutCells")>2,"did not exercise multi-module collapse");
    const auto direct=fusion_structure_mass({{"cppFusionModules",removed}},d);
    report["removedKg"]=direct.mass;
    sim.split_disconnected();
    // A wide shot can also unbolt isolated fittings. They become additional
    // salvage. The exact debris budget is the complement of all retained masks.
    std::string free(removed.size(),'1');
    for(const auto& s:sim.ships)for(const auto& piece:s.parts){
        const auto owned=text(piece,"cppFusionModules");
        check(report,owned.size()==free.size(),"missing remnant mask");
        for(size_t i=0;i<owned.size();++i)if(owned[i]=='1'){
            check(report,free.at(i)=='1'&&removed.at(i)=='0',"module ownership overlap");
            free[i]='0';
        }
    }
    const auto expected=fusion_structure_mass({{"cppFusionModules",free}},d);
    const auto isolated=std::count(free.begin(),free.end(),'1')-std::count(removed.begin(),removed.end(),'1');
    report["additionalLooseModules"]=isolated;
    auto check_stage=[&](Simulation& s,const char* k){
        auto m=measure(s,ref,initial,mirror);
        Vec2d weighted{};
        double inertia=0.;
        for(auto& f:s.debris)if(flag(f,"cppFragment")){
            double mass=number(f,"fragmentMassKg");
            Vec2d q{number(f,"fragmentOriginX"),number(f,"fragmentOriginY")};
            weighted=weighted+q*mass;
            inertia+=number(f,"fragmentInertiaKgM2")+mass*q.dot(q);
        }
        auto dc=(weighted-Vec2d{expected.moment_x,(mirror?-1.:1.)*expected.moment_y}).length()/expected.mass;
        double rel=std::abs(inertia-expected.inertia)/expected.inertia;
        double massDelta=number(m,"fragmentMassKg")-expected.mass;
        report[k]={{"fragmentBodies",number(m,"fragments")},{"hulls",number(m,"hulls")},{"centroidErrorM",dc},{"relInertiaError",rel},
            {"fragmentMassDeltaKg",massDelta},{"totalMassDeltaKg",number(m,"massDeltaKg")},{"debrisVelocityDriftMS",number(m,"debrisVelocityDriftMS")}};
        check(report,number(m,"fragments")>=2&&number(m,"fragments")<=2+isolated*2,std::string(k)+" fragment count");
        check(report,std::abs(massDelta)<1.e-5&&std::abs(number(m,"massDeltaKg"))<1.e-5,std::string(k)+" mass balance");
        check(report,dc<1.e-7,std::string(k)+" centroid");
        check(report,rel<1.e-7,std::string(k)+" inertia");
        check(report,number(m,"debrisVelocityDriftMS")<1.e-7,std::string(k)+" velocity");
    };
    check_stage(sim,"split");
    Simulation restored(&c);restored.restore(Json::parse(sim.save().dump()));restored.split_disconnected();
    check(report,shape(restored)==shape(sim),"wide hit restore changed rings");
    check_stage(restored,"restored");
}
void run(Catalog& c,const std::string& id,bool mirror,bool staged,bool nearOrigin,Json& report){
    auto p=c.default_part(id,"p-drive");p["x"]=4.125;p["y"]=-3.625;p["angle"]=mirror?-.721:.721;p["mirrored"]=mirror;
    const auto variant=text(c.definition(p),"fusionVariant");
    report={{"variant",variant},{"mirrored",mirror},{"partAngleRad",number(p,"angle")},{"incremental",staged}};
    Simulation sim(&c);sim.reset({{"name","splitprobe"},{"rootId","p-drive"},{"parts",Json::array({p})}},false);
    auto& body=*sim.player();body.state.theta=mirror?1.09:-.946;body.state.omega=mirror?-.271:.239;
    if(nearOrigin){body.state.x=6628.5;body.state.y=865.;body.state.vx=1.347;body.state.vy=-7.553;}
    report["world"]=nearOrigin?"local_orbit":"default";
    report["initialComKm"]={body.state.x,body.state.y};
    const double largest=std::max(std::abs(body.state.x),std::abs(body.state.y));
    const double ulpM=1000.*(std::nextafter(largest,INFINITY)-largest);
    report["coordinateUlpM"]=ulpM;
    // Multiple COM-origin rebases and km-to-m conversions, including split and restore.
    report["toleranceM"]=std::max(1.e-8,6.*ulpM);
    const auto ref=origin(body,body.parts.at(0));const double initial=number(body.stats,"massKg");
    report["initialKg"]=initial;report["bodyOmega"]=body.state.omega;report["bodyTheta"]=body.state.theta;
    auto shoot=[&](Simulation& world,Vec2d point,double r,bool step){
        bool cut=false;
        for(auto& s:world.ships){
            for(auto& part:s.parts){
                auto d=c.definition(part);
                if(cut_fusion_structure(part,d,point,r)){
                    check(report,!cut_fusion_structure(part,d,point,r),"same hole removed twice");
                    if(step)world.refresh_ship_stats(s);
                    cut=true;break;
                }
            }
            if(cut)break;
        }
        if(!cut)report["alreadyMissing"]=number(report,"alreadyMissing")+1.;
        if(step)world.split_disconnected();
    };
    if(variant=="bronto")for(double y:{-10.,-6.,-2.,2.,6.,10.})shoot(sim,{19.1,y},2.25,staged);
    else if(variant=="titan")for(double y:{-19.17,-10.6,-7.2,7.2,10.6,19.17})shoot(sim,{65.,y},1.,staged);
    else for(int i:{23,15,0,-15,-23})shoot(sim,{0.,i*19.25/91.},.8,staged);
    sim.split_disconnected();verify(report,measure(sim,ref,initial,mirror),"first",2);
    auto save=sim.save().dump();report["saveBytes"]=save.size();
    Simulation resumed(&c);resumed.restore(Json::parse(save));resumed.split_disconnected();
    check(report,shape(sim)==shape(resumed),"first save changed rings");
    verify(report,measure(resumed,ref,initial,mirror),"restored",2);
    if(variant=="bronto")shoot(resumed,{-10.,7.5},1.1,true);
    else if(variant=="titan")shoot(resumed,{17.5,-5.},1.75,true);
    else for(int i:{23,15,0,-15,-23})shoot(resumed,{10.8,i*19.25/91.},.8,true);
    size_t expected=variant=="z-pinch"?3:2;
    verify(report,measure(resumed,ref,initial,mirror),"second",expected);
    check(report,number(report["second"],"fragmentMassKg")>number(report["first"],"fragmentMassKg"),"re-cut no new fragments");
    Simulation final(&c);final.restore(Json::parse(resumed.save().dump()));final.split_disconnected();
    check(report,shape(resumed)==shape(final),"second save changed rings");
    verify(report,measure(final,ref,initial,mirror),"restoredSecond",expected);
}
}
int main(int argc,char** argv){
    Catalog c;c.load("godot/data");Json result={{"passed",true},{"cases",Json::array()}};
    for(std::string name:{"engine-daedalus-titan","engine-daedalus-bronto","engine-z-pinch"})for(bool mirror:{false,true})for(bool staged:{true,false})for(bool nearOrigin:{false,true}){
        Json report;
        try{run(c,name,mirror,staged,nearOrigin,report);}catch(std::exception& e){report["failures"].push_back(e.what());}
        if(report.contains("failures"))result["passed"]=false;
        std::cout<<name<<" mirror="<<mirror<<" staged="<<staged<<" near="<<nearOrigin<<" "<<report.value("failures",Json::array()).dump()<<std::endl;
        result["cases"].push_back(std::move(report));
    }
    for(std::string name:{"engine-daedalus-titan","engine-daedalus-bronto","engine-z-pinch"})for(bool mirror:{false,true}){
        Json report;
        try{large_cut(c,name,mirror,report);}catch(std::exception& e){report["failures"].push_back(e.what());}
        if(report.contains("failures"))result["passed"]=false;
        std::cout<<"large cut "<<report.dump()<<std::endl;
        result["chipAggregation"].push_back(std::move(report));
    }
    for(const auto& test:result["cases"]){
        auto& record=result["metrics"][text(test,"world","unknown")];
        record["cases"]=1+int(number(record,"cases"));
        record["maxCoordinateUlpM"]=number(test,"coordinateUlpM");
        record["toleranceM"]=number(test,"toleranceM");
        for(auto key:{"first","restored","second","restoredSecond"})if(test.contains(key)){
            auto& b=test.at(key);
            for(auto field:{"vertexDriftM","vertexVelocityDriftMS","debrisOriginDriftM","debrisVelocityDriftMS","originDriftM","originVelocityDriftMS","omegaChange"})high(record,field,number(b,field));
            high(record,"maxAbsMassDeltaKg",std::abs(number(b,"massDeltaKg")));
        }
    }
    result["propulsion"]=fusion_propulsion_self_test(c);
    std::cout<<result.at("metrics").dump()<<std::endl;
    write_json_file(argv[1],result);
    return flag(result,"passed")?0:1;
}