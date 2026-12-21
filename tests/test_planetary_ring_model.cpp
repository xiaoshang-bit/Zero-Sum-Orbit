#include "ui/saturn_profile.hpp"
#include "core/version.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>

using nlohmann::json;
namespace rings=moonflight::planetary_rings;
namespace {
int assertions=0;
json evidence=json::array();
void check(bool okay,const std::string& why){++assertions;if(!okay)throw std::runtime_error(why);}
void near(double actual,double expected,double tolerance,const std::string& why){check(std::isfinite(actual)&&std::abs(actual-expected)<=tolerance,why);}
const rings::Band& at_radius(const std::string& id,double center,const std::string& name){
    const rings::Band* found=nullptr;
    for(const auto& band:rings::bands(id))if(std::abs((band.inner+band.outer)*.5-center)<.05){check(!found,name+": unique published radial landmark");found=&band;}
    check(found!=nullptr,name+": published ring family is present");return *found;
}
const rings::Gap& at_gap(double inner,double outer,const std::string& name){
    const rings::Gap* found=nullptr;
    for(const auto& gap:rings::gaps("saturn"))if(std::abs(gap.inner-inner)<.05&&std::abs(gap.outer-outer)<.05){check(!found,name+": unique published gap");found=&gap;}
    check(found!=nullptr,name+": published gap boundaries are present");return *found;
}
void valid_parameters(){
    check(rings::supported("saturn")&&rings::supported("uranus"),"Both authored ring systems are supported");
    for(const auto& id:{std::string("saturn"),std::string("uranus")}){
        const double planet_radius=id=="saturn"?60268.:25559.;
        check(!rings::bands(id).empty()&&std::isfinite(rings::outer_radius(id))&&rings::outer_radius(id)>planet_radius,"Ring system has a finite positive bounding radius");
        double farthest=0.;
        for(const auto& band:rings::bands(id)){
            check(std::isfinite(band.inner)&&std::isfinite(band.outer)&&band.inner>planet_radius&&band.outer>band.inner,"Every annulus has finite, positive, non-inverted radii outside the planet");
            check(std::isfinite(band.optical_depth)&&band.optical_depth>=0,"Every optical depth is finite and nonnegative");
            check(std::isfinite(band.eccentricity)&&band.eccentricity>=0&&band.eccentricity<1,"Scientific eccentricity metadata remains finite and bounded; renderer annuli remain circular");
            check(std::isfinite(band.width_variation)&&band.width_variation>=0&&band.width_variation<1,"Scientific width-variation metadata remains finite and bounded");
            for(double channel:band.color)check(std::isfinite(channel)&&channel>=0&&channel<=1,"Rendering color channels remain finite normalized values");
            farthest=std::max(farthest,band.outer);
        }
        check(rings::outer_radius(id)>=farthest,"Declared render bounds include all modeled broad and narrow ring bands");
        double previous_outer=0.;
        for(const auto& gap:rings::gaps(id)){
            check(std::isfinite(gap.inner)&&std::isfinite(gap.outer)&&gap.inner>planet_radius&&gap.outer>gap.inner,"Every empty gap has finite ordered boundaries");
            check(gap.inner>=previous_outer&&gap.outer<=rings::outer_radius(id),"Empty gaps are ordered, disjoint and within the system bound");previous_outer=gap.outer;
        }
        evidence.push_back({{"case","valid-parameters"},{"body",id},{"bandCount",rings::bands(id).size()},{"gapCount",rings::gaps(id).size()},{"farthestBandKm",farthest},{"outerRadiusKm",rings::outer_radius(id)}});
    }
    check(!rings::supported("earth")&&rings::bands("earth").empty()&&rings::gaps("earth").empty()&&rings::outer_radius("earth")==0,"Unsupported bodies do not acquire a ring system");
}
void uranus_published_landmarks(){
    // Independent numerical oracles from the PDS vital table, not an alternate
    // implementation of model construction. Values are center km / width km.
    struct Landmark {const char* name;double center,width;};
    const Landmark published[]={
        {"Zeta",39600,3500},{"Six",41838,1.53},{"Five",42234,2.28},{"Four",42571,2.33},
        {"Alpha",44718,8.46},{"Beta",45661,9.49},{"Eta",47176,1.6},{"Gamma",47627,2.15},
        {"Delta",48300,4.6},{"Lambda",50024,2.3},{"Epsilon",51149,58.1},{"Nu",67300,3800},{"Mu",97700,17000}};
    check(rings::bands("uranus").size()==13,"Model contains all thirteen selected Uranus main ring families");
    json landmarks=json::array();
    for(const auto& expected:published){
        const auto& band=at_radius("uranus",expected.center,expected.name);
        near((band.inner+band.outer)*.5,expected.center,.05,std::string(expected.name)+": center follows PDS km scale");
        near(band.outer-band.inner,expected.width,.01,std::string(expected.name)+": physical width follows PDS km scale");
        landmarks.push_back({{"family",expected.name},{"centerKm",(band.inner+band.outer)*.5},{"widthKm",band.outer-band.inner}});
    }
    const auto& six=at_radius("uranus",41838,"Six"),&epsilon=at_radius("uranus",51149,"Epsilon");
    check(six.outer-six.inner<2.,"Narrow inner rings retain kilometer widths rather than a broad decorative torus");
    near(epsilon.eccentricity,.00794,1e-8,"Epsilon retains its published strong eccentricity");
    const double mean_width=epsilon.outer-epsilon.inner,minimum=mean_width*(1-epsilon.width_variation),maximum=mean_width*(1+epsilon.width_variation);
    near(minimum,20.,1.,"Epsilon scientific minimum-width metadata matches the independent NASA 20 km landmark");
    near(maximum,96.,1.,"Epsilon scientific maximum-width metadata matches the independent NASA 96 km landmark");
    check(epsilon.optical_depth>=.5&&epsilon.optical_depth<=2.3,"Epsilon opacity remains within its published optical-depth range");
    evidence.push_back({{"case","uranus-published-landmarks"},{"families",landmarks},{"epsilonMinimumWidthKm",minimum},{"epsilonMaximumWidthKm",maximum},{"epsilonEccentricity",epsilon.eccentricity}});
}
void saturn_published_gaps(){
    const rings::Band* cassini=nullptr,*a_ring=nullptr;
    for(const auto& band:rings::bands("saturn")){
        if(std::abs(band.inner-117500)<.05&&std::abs(band.outer-122050)<.05)cassini=&band;
        if(std::abs(band.inner-122050)<.05&&std::abs(band.outer-136770)<.05)a_ring=&band;
    }
    check(cassini&&a_ring,"Published Cassini division and A-ring radial boundaries are retained");
    check(cassini->optical_depth>0&&cassini->optical_depth<=.2&&cassini->optical_depth<a_ring->optical_depth,"Cassini division is a lower-opacity region, not an entirely empty gap");
    const auto& huygens=at_gap(117500,117930,"Huygens inside Cassini");
    const auto& encke=at_gap(133423,133745,"Encke"),&keeler=at_gap(136487,136522,"Keeler");
    check(huygens.inner>=cassini->inner&&huygens.outer<cassini->outer,"The Huygens sub-gap does not erase the entire Cassini division");
    check(encke.inner>a_ring->inner&&encke.outer<keeler.inner&&keeler.outer<a_ring->outer,"Encke and Keeler are correctly ordered interior A-ring gaps");
    near(encke.outer-encke.inner,322.,.01,"Encke width matches published boundaries");
    near(keeler.outer-keeler.inner,35.,.01,"Keeler width matches published boundaries");
    evidence.push_back({{"case","saturn-published-gaps"},{"cassiniDivisionKm",{cassini->inner,cassini->outer}},{"huygensGapKm",{huygens.inner,huygens.outer}},{"enckeGapKm",{encke.inner,encke.outer}},{"keelerGapKm",{keeler.inner,keeler.outer}}});
}
void saturn_profile_integrity(){
    const auto profile=rings::saturn_profile();
    auto opacity=[&](int km){return int(profile.at(4*(km-rings::profile_origin)+3));};
    check(rings::main_end==136770 && rings::SATURN_FIRST_KM==74491,"PPS main profile has a 1 km grid covering C through A");
    check(opacity(74490)==0&&opacity(136770)==0,"No light beyond the measured main ring boundaries");
    for(const int edge:{77748,87343,88686,90200,117500,118188,118590,118930,119402,119845,120231,120304,133423,136487})
        check(opacity(edge)==0,"Resolved gap starts at its PDS mean radius");
    for(const int mid:{77878,87510,88710,90160,117815,117908,118250,120055})
        check(opacity(mid)>25,"Narrow material survives inside or beside the gaps");
    check(opacity(133422)>30 && opacity(133744)==0 && opacity(133745)>30,"Encke gap is 322 km across");
    check(opacity(136486)>25 && opacity(136521)==0 && opacity(136522)>25,"Keeler gap is 35 km across");
    auto average=[&](int a,int b){
        double sum=0.;
        for(int km=a;km<b;++km)sum+=opacity(km);
        return sum/((b-a)*255.);
    };
    const double c=average(75000,91000),b=average(92000,117500),a=average(122050,136770);
    check(b>a && a>c && c>.02,"PPS encodes denser B ring and translucent C ring");
    check(average(132900,133140)>.20,"Old green double of the Encke gap is absent");
    // All RGB components describe the same radial support even after
    // downsampling. Check the entire mip pyramid, including row boundaries.
    size_t invalid=0;
    for(size_t i=0;i<profile.size();i+=4){
        if(profile[i]>profile[i+3]||profile[i]<profile[i+1]||profile[i+1]<profile[i+2])++invalid;
    }
    check(invalid==0,"All mip levels have ordered warm colors bounded by opacity");
    evidence.push_back({{"case","saturn-profile"},{"profileKm",rings::SATURN_OPACITY.size()},
                        {"meanAlphaABC",{a,b,c}},{"atlasBytes",profile.size()},{"invalidColors",invalid}});
}
void renderer_policy(){
    const auto normal=rings::render_pole();
    check(normal==std::array<double,3>{0.,0.,1.},"Absolute top-down world uses one fixed face-on renderer normal for all concentric circular ring systems");
    check(normal!=rings::pole_screen("saturn")&&normal!=rings::pole_screen("uranus"),"Physical IAU pole metadata is distinct from the renderer policy and cannot supply its tilt");
    evidence.push_back({{"case","renderer-policy"},{"absoluteTopDown",true},{"renderPole",normal},
                        {"scope","Pure-header fixed-normal policy check; actual shader/C++ draw integration and final circle screenshots are separate evidence."}});
}
void pole_metadata(){
    const auto saturn=rings::pole_screen("saturn"),uranus=rings::pole_screen("uranus");
    // Independent scientific-reference invariants only. The game renderer
    // never consumes these normals: all visible ring systems are face-on.
    check(saturn[0]>0&&saturn[1]<0&&saturn[2]>.85&&saturn[2]<.92,"Saturn IAU metadata retains the independently published reference direction");
    check(uranus[0]<0&&uranus[1]>0&&uranus[2]>.10&&uranus[2]<.18,"Uranus IAU metadata retains the independently published reference direction");
    check(std::abs(uranus[2])<std::abs(saturn[2])*.25,"Distinct scientific pole metadata is preserved without changing the fixed renderer policy");
    json samples=json::array();
    const double century=36525.*86400.;
    for(const auto& id:{std::string("saturn"),std::string("uranus")})for(double time:{0.,86400.,31557600.,-century,century,-1e12,1e12,-1e15,1e15}){
        auto pole=rings::pole_screen(id,time);double norm2=0.;
        for(double component:pole){check(std::isfinite(component)&&std::abs(component)<=1+1e-14,"Pole remains finite and bounded over negative and long time inputs");norm2+=component*component;}
        near(norm2,1.,2e-12,"Pole remains a unit normal over all bounded finite time inputs");
        samples.push_back({{"body",id},{"seconds",time},{"poleScreen",pole},{"normSquared",norm2}});
    }
    evidence.push_back({{"case","pole-metadata"},{"metadataOnly",true},{"saturnMetadataPoleZ",saturn[2]},{"uranusMetadataPoleZ",uranus[2]},{"samples",samples}});
}
}
int main(int argc,char** argv){
    std::string output;
    for(int i=1;i<argc;++i)if(std::string(argv[i])=="--output"&&i+1<argc)output=argv[++i];
    json report={{"test","test_planetary_ring_model"},{"version",moonflight::APP_VERSION},{"passed",false},{"tests",json::array()},
        {"scope","Pure-header absolute-top-down renderer-policy, published ring-parameter and scientific-metadata checks; no core library, GPU, screenshot, photometric accuracy or performance claim."},
        {"rendererPolicy",{{"absoluteTopDown",true},{"renderPole",rings::render_pole()},{"scientificPoleIsMetadataOnly",true}}},
        {"limits",{"All game ring systems use concentric circles under the absolute-top-down world rule; IAU pole/eccentricity are reference metadata, not renderer projection.","Thirteen selected Uranus main families; diffuse sheets/extensions are not a complete occultation catalog.","Colors and sub-ringlet appearance are rendering approximations.","Extreme-time pole checks establish finite normalized reference metadata, not long-term astronomical calibration or a rendered ellipse.","Single-pass draw integration and final concentric-circle screenshots are outside this header test."}},
        {"sources",{"https://pds-rings.seti.org/uranus/uranus_rings_table.html","https://pds-rings.seti.org/saturn/saturn_rings_table.html","https://pds-rings.seti.org/voyager/pps/profiles.html","https://science.nasa.gov/resource/ringscape-in-color/","https://nssdc.gsfc.nasa.gov/planetary/factsheet/uranringfact.html","https://nssdc.gsfc.nasa.gov/planetary/factsheet/satringfact.html","https://nssdc.gsfc.nasa.gov/planetary/factsheet/saturnfact.html","https://nssdc.gsfc.nasa.gov/planetary/factsheet/uranusfact.html"}}};
    const std::vector<std::pair<std::string,void(*)()>> cases={{"valid-parameters",valid_parameters},{"uranus-published-landmarks",uranus_published_landmarks},{"saturn-published-gaps",saturn_published_gaps},{"saturn-profile",saturn_profile_integrity},{"renderer-policy",renderer_policy},{"pole-metadata",pole_metadata}};
    for(const auto& item:cases){
        const int before=assertions;json row={{"case",item.first},{"passed",false}};
        try{item.second();row["passed"]=true;}catch(const std::exception& e){row["error"]=e.what();}
        row["assertions"]=assertions-before;report["tests"].push_back(row);
    }
    report["passed"]=true;for(const auto& row:report["tests"])if(!row["passed"].get<bool>())report["passed"]=false;
    report["assertions"]=assertions;report["evidence"]=evidence;
    if(!output.empty()){std::ofstream stream(output);if(!stream){std::cerr<<"Cannot write ring-model report: "<<output<<'\n';return 2;}stream<<report.dump(2)<<'\n';}
    std::cout<<report.dump(2)<<'\n';return report["passed"].get<bool>()?0:1;
}
