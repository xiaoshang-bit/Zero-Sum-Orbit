#include "ui/fragment_visual_variation.hpp"
#include <iostream>
#include <set>

using namespace moonflight;
namespace {
int checks=0;
void require(bool value,const char* why){++checks;if(!value)throw std::runtime_error(why);}
Json plan_json(const visual::FractureBurst& plan){Json result=Json::array();for(int i=0;i<plan.count;++i){const auto& chip=plan.chips[size_t(i)];Json points=Json::array();for(int j=0;j<chip.vertices;++j)points.push_back({chip.polygon[size_t(j)].x,chip.polygon[size_t(j)].y});result.push_back({{"points",points},{"radius",chip.radius_m},{"angle",chip.angle},{"spin",chip.spin},{"launch",chip.launch_s},{"life",chip.lifetime_s},{"velocity",{chip.velocity_ms.x,chip.velocity_ms.y}}});}return result;}
}
int main(int argc,char** argv){
    std::string output;for(int i=1;i<argc;++i)if(std::string(argv[i])=="--output"&&i+1<argc)output=argv[++i];
    Json report={{"test","test_fragment_visual_variation"},{"passed",false}},evidence=Json::array();
    try{
        Json source={{"ownerId","same-ship"},{"sourcePartId","tank-0"},{"sourceTypeId","tank-small"},{"id","fragment-0"},{"bornTimeS",12.5},{"age",.1},{"s",{{"theta",.2},{"omega",.7}}}};
        const auto original=source;const uint32_t seed=visual::fragment_variation_seed(source);
        auto live=source;live["age"]=.42;live["temperatureK"]=1800.;live["s"]["theta"]=1.8;
        require(visual::fragment_variation_seed(live)==seed,"redraw, heat and changing pose never re-randomize a fracture");
        auto loaded=Json::parse(source.dump());require(visual::fragment_variation_seed(loaded)==seed,"saved instance identity recreates the same fracture");
        for(const auto* field:{"ownerId","sourcePartId","sourceTypeId","id"}){auto different=source;different[field]=text(different,field)+"-other";require(visual::fragment_variation_seed(different)!=seed,"each identity component distinguishes instances");}
        auto next_event=source;next_event["bornTimeS"]=12.75;require(visual::fragment_variation_seed(next_event)!=seed,"repeated part destruction at a later time varies the visual event");
        const std::vector<Vec2d> polygon={{-1.,-.6},{.7,-.6},{1.,.1},{.4,.7},{-.8,.5}};
        std::set<std::string> layouts;std::set<int> counts,vertices;std::set<double> sizes,launches;
        for(auto style:{visual::FractureStyle::metal,visual::FractureStyle::brittle,visual::FractureStyle::laminate})for(int instance=0;instance<24;++instance){
            auto piece=source;piece["sourcePartId"]="same-type-part-"+std::to_string(instance);piece["id"]="physical-shard-"+std::to_string(instance);
            const auto identity=visual::fragment_variation_seed(piece);const auto plan=visual::fragment_fracture_burst(identity,1.,style);
            require(plan.count>=2&&plan.count<=6,"cosmetic count remains bounded");
            require(plan_json(plan)==plan_json(visual::fragment_fracture_burst(identity,1.,style)),"rebuilding a dropped cache entry gives the identical shapes and timing");
            layouts.insert(plan_json(plan).dump());counts.insert(plan.count);
            const auto facets=visual::fragment_fracture_facets(polygon,identity,style);
            require(facets.size()>=2&&facets.size()<=4,"each visible main shard has bounded irregular fracture faces");
            for(const auto& facet:facets)for(auto q:facet.points)for(size_t edge=0;edge<polygon.size();++edge){const auto a=polygon[edge],b=polygon[(edge+1)%polygon.size()];require((b.x-a.x)*(q.y-a.y)-(b.y-a.y)*(q.x-a.x)>=-1e-12,"new fracture faces stay inside the unchanged physical polygon");}
            for(int i=0;i<plan.count;++i){const auto& chip=plan.chips[size_t(i)];vertices.insert(chip.vertices);sizes.insert(chip.radius_m);launches.insert(chip.launch_s);
                require(chip.vertices>=3&&chip.vertices<=7&&chip.radius_m>0&&chip.radius_m<=.12,"chip silhouettes and sizes are varied within the mesh bounds");
                require(!visual::sample_fracture_chip(chip,-.1).visible&&!visual::sample_fracture_chip(chip,chip.launch_s+chip.lifetime_s+.001).visible,"chips do not exist before birth or after their finite lifetime");
                const double age=chip.launch_s+.08;const auto a=visual::sample_fracture_chip(chip,age),b=visual::sample_fracture_chip(chip,age+1e-5);
                require(a.visible&&b.visible&&std::isfinite(a.opacity)&&a.opacity>0&&a.opacity<=1,"timed cosmetic samples are finite and visible");
                require(std::abs((b.offset_m-a.offset_m).x-chip.velocity_ms.x*1e-5)<1e-12&&std::abs((b.angle-a.angle)-chip.spin*1e-5)<1e-12,"position and rotation are continuous across adjacent animation samples");
                for(int j=0;j<chip.vertices;++j)require(std::isfinite(chip.polygon[size_t(j)].x)&&std::isfinite(chip.polygon[size_t(j)].y),"cached chip vertices remain finite");
            }
            if(instance<3)evidence.push_back({{"style",int(style)},{"partId",text(piece,"sourcePartId")},{"seed",identity},{"burst",plan_json(plan)}});
        }
        require(layouts.size()==72&&counts.size()>=4&&vertices.size()==5&&sizes.size()>30&&launches.size()>30,"same-type parts vary in layout, count, silhouette, scale and release timing");
        require(source==original,"visual generation never writes a physical record or advances simulation RNG");
        require(visual::fragment_fracture_burst(seed,0,visual::FractureStyle::metal).count==0,"invalid footprint cannot create cosmetic particles");
        report["passed"]=true;report["uniquePlans"]=layouts.size();report["differentCounts"]=counts.size();report["silhouetteVertexCounts"]=vertices;
    }catch(const std::exception& error){report["error"]=error.what();}
    report["assertions"]=checks;report["evidence"]=evidence;report["scope"]="Pure visual model: stable instance/event seed, bounded irregular edge faces and finite continuous cosmetic chips. No collision, mass, damage, physical trajectories or simulation RNG change.";
    if(!output.empty())write_json_file(output,report);std::cout<<report.dump(2)<<"\n";return report.at("passed").get<bool>()?0:1;
}
