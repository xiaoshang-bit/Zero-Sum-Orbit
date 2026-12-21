#include "core/catalog.hpp"
#include "ui/navigation_display_selftest.hpp"
#include <iostream>

namespace {
void verify_burn_ranges(moonflight::Json& report){
    using namespace moonflight;
    const auto earth=body("earth",0.);
    const auto start=circular_state("earth",400.,.35);
    const navigation_display::Frame frame{{{earth.x,earth.y},1600.,900.,18000.},"earth",0.};
    Json legs=Json::array();
    for(int stage=1;stage<=2;++stage){
        const double begin=100.*stage,cutoff=begin+38.125;
        auto sample=[&](double t){
            auto p=state_to_json(conic_state_at(start,t,"earth"));
            p["planned"]=true;p["stage"]=stage;
            return p;
        };
        Json leg={{"stage",stage},{"points",Json::array({sample(begin),sample(cutoff)})}};
        if(stage==1)leg["coastPoints"]=Json::array({sample(cutoff),sample(begin+100.)});
        else leg["coast"]=Json::array({Json{{"stage",stage},{"planned",true},{"reference","earth"},
            {"start",sample(cutoff)},{"endTime",begin+100.}}});
        legs.push_back(std::move(leg));
    }
    const auto path=navigation_display::node_path(Json::object(),{{"legs",legs}},frame);
    int joins=0;
    for(size_t i=1;i<path.points.size();++i){
        const auto& a=path.points[i-1];const auto& b=path.points[i];
        if(a.stage!=b.stage)continue;
        const double cutoff=a.stage*100.+38.125;
        if(a.powered!=b.powered){
            if(!a.powered||a.time!=cutoff||b.time!=cutoff||(b.screen-a.screen).length()>1e-6)
                throw std::runtime_error("Discontinuous burn-to-coast transition");
            ++joins;
        }else if(a.powered?b.time>cutoff:a.time<cutoff)
            throw std::runtime_error("Incorrect thrust color interval");
    }
    if(joins!=2)throw std::runtime_error("Expected a cutoff in each planned stage");
    report["burnCoastTransitions"]=joins;
    report["assertions"]=int(number(report,"assertions"))+joins;
}
}

int main(int argc,char** argv){try{
    moonflight::Catalog catalog;catalog.load(argc>1?argv[1]:"godot/data");
    auto report=moonflight::navigation_display::regression_checks();
    verify_burn_ranges(report);
    std::cout<<report.dump(2)<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
