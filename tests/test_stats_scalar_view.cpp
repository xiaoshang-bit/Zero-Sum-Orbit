#include "core/stats_scalar_view.hpp"
#include "core/version.hpp"
#include <array>
#include <cassert>
#include <cstring>
#include <iostream>
#include <limits>
#include <stdexcept>

#ifdef NDEBUG
#error This contract test must be compiled with assertions enabled.
#endif

using namespace moonflight;
namespace {
size_t assertions=0,cases=0;
struct Field {StatsScalarView::Field id;const char* key;};
constexpr std::array<Field,21> fields={{
    {StatsScalarView::angle,"angle"},{StatsScalarView::attached,"attached"},
    {StatsScalarView::chargeWh,"chargeWh"},{StatsScalarView::crewDisabled,"crewDisabled"},
    {StatsScalarView::destroyed,"destroyed"},{StatsScalarView::electronicsFailed,"electronicsFailed"},
    {StatsScalarView::enabled,"enabled"},{StatsScalarView::fuelKg,"fuelKg"},
    {StatsScalarView::generatorLevel,"generatorLevel"},{StatsScalarView::gunAimAngle,"gunAimAngle"},
    {StatsScalarView::health,"health"},{StatsScalarView::infraredAimAngle,"infraredAimAngle"},
    {StatsScalarView::laserAimAngle,"laserAimAngle"},{StatsScalarView::mirrored,"mirrored"},
    {StatsScalarView::radiatorDeployment,"radiatorDeployment"},{StatsScalarView::reactorDecayHeatW,"reactorDecayHeatW"},
    {StatsScalarView::reactorScrammed,"reactorScrammed"},{StatsScalarView::solarDeployment,"solarDeployment"},
    {StatsScalarView::temperatureK,"temperatureK"},{StatsScalarView::x,"x"},{StatsScalarView::y,"y"}
}};
void check(bool okay,const std::string& why){++assertions;if(!okay)throw std::runtime_error(why);}
bool same_bits(double a,double b){return std::memcmp(&a,&b,sizeof(a))==0;}
bool exact_json(const Json& a,const Json& b){
    if(a.type()!=b.type())return false;
    // Discarded values are a parser sentinel and compare unequal even to
    // themselves; equal type already identifies their complete empty state.
    if(a.is_discarded())return true;
    if(a.is_number_float())return same_bits(a.get<double>(),b.get<double>());
    if(a.is_array()){if(a.size()!=b.size())return false;for(size_t i=0;i<a.size();++i)if(!exact_json(a[i],b[i]))return false;return true;}
    if(a.is_object()){if(a.size()!=b.size())return false;auto right=b.begin();for(auto left=a.begin();left!=a.end();++left,++right)if(left.key()!=right.key()||!exact_json(left.value(),right.value()))return false;return true;}
    return a==b;
}
void verify(const Json& source,const std::string& context){
    ++cases;const Json before=source;const StatsScalarView view(source);
    const std::array<double,7> fallbacks={{0.0,-135.25,-0.0,1.0,std::numeric_limits<double>::infinity(),-std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}};
    for(const auto& field:fields){
        check(same_bits(view.number(field.id),moonflight::number(source,field.key)),context+" default number: "+field.key);
        check(view.flag(field.id)==moonflight::flag(source,field.key),context+" default flag: "+field.key);
        for(const double fallback:fallbacks)
            check(same_bits(view.number(field.id,fallback),moonflight::number(source,field.key,fallback)),context+" typed number/fallback: "+field.key);
        for(const bool fallback:{false,true})
            check(view.flag(field.id,fallback)==moonflight::flag(source,field.key,fallback),context+" typed bool/fallback: "+field.key);
    }
    check(exact_json(source,before),context+" read-only source changed");
}
}

int main(){try{
    check(fields.size()==StatsScalarView::Count,"test field map must cover every field");
    for(size_t i=1;i<fields.size();++i)check(std::string_view(fields[i-1].key)<std::string_view(fields[i].key),"test keys must be strictly ordered");
    const double nan=std::numeric_limits<double>::quiet_NaN();
    const std::vector<std::pair<std::string,Json>> values={
        {"null",nullptr},{"signed integer",Json::number_integer_t(-132)},
        {"signed min",std::numeric_limits<Json::number_integer_t>::min()},
        {"signed max",std::numeric_limits<Json::number_integer_t>::max()},
        {"unsigned",Json::number_unsigned_t(132)},
        {"unsigned max",std::numeric_limits<Json::number_unsigned_t>::max()},
        {"float",1.2345678901234567},{"positive zero",0.0},{"negative zero",-0.0},
        {"positive infinity",std::numeric_limits<double>::infinity()},
        {"negative infinity",-std::numeric_limits<double>::infinity()},
        {"NaN",nan},{"denormal",std::numeric_limits<double>::denorm_min()},
        {"true",true},{"false",false},{"numeric string","125.5"},{"bool string","true"},
        {"empty string",""},{"array",Json::array({1,2,false})},
        {"object",Json{{"nested",true}}},{"binary",Json::binary({0,127,255})},
        {"discarded",Json::parse("{",nullptr,false)}
    };
    verify(Json::object(),"all fields absent");
    // Primitive and non-object source values preserve common.hpp's find/end
    // behavior, rather than treating an array or bool as a scalar field bag.
    for(const auto& fixture:values)verify(fixture.second,"non-object "+fixture.first);
    for(const auto& fixture:values){
        Json all=Json::object();for(const auto& field:fields)all[field.key]=fixture.second;
        verify(all,"all fields "+fixture.first);
        for(const auto& field:fields){
            Json one=Json::object();one[field.key]=fixture.second;
            verify(one,std::string("only ")+field.key+" = "+fixture.first);
        }
    }
    // Unknown names before, between and beyond selected keys must not disrupt
    // the merge. Reconstruct the view after each edit; no view crosses a writer.
    Json mixed={{"",1},{"a",2},{"angl",3},{"angle!",4},{"attached!",5},
        {"crewD",6},{"fuel",7},{"health!",8},{"reactor",9},{"solar",10},
        {"temperature",11},{"x!",12},{"yy",13},{"zzzz",14}};
    for(size_t i=0;i<fields.size();++i)mixed[fields[i].key]=values[i%values.size()].second;
    verify(mixed,"mixed types with unknown interleaved names");
    for(const auto& field:fields){mixed.erase(field.key);verify(mixed,std::string("sparse field removal ")+field.key);}
    for(auto field=fields.rbegin();field!=fields.rend();++field){mixed[field->key]=true;verify(mixed,std::string("reverse insertion ")+field->key);}
    const Json copied=mixed;verify(copied,"new object identity");

    check(moonflight::number(Json{{"x",true}},"x",7)==7,"common number does not accept bool");
    check(!moonflight::flag(Json{{"x",1}},"x",false),"common flag does not accept integer");
    check(std::signbit(moonflight::number(Json{{"x",-0.0}},"x")),"common preserves signed zero");
    check(std::isnan(moonflight::number(Json{{"x",nan}},"x")),"common permits in-memory NaN");
    assert(assertions>10000&&cases>400);
    std::cout<<Json{{"passed",true},{"assertions",assertions},{"cases",cases},{"version",APP_VERSION},{"fields",fields.size()},
        {"scope","all 21 fields against common.hpp number/flag, typed defaults, sparse/primitive/mixed source objects, ordered merge noise, integer/unsigned/float/bool/string/null/array/object/binary/discarded values, exact signed-zero/NaN/infinity bits, source unchanged"}}.dump()<<std::endl;
    return 0;
}catch(const std::exception& error){std::cerr<<Json{{"passed",false},{"assertions",assertions},{"cases",cases},{"error",error.what()}}.dump()<<std::endl;return 1;}}
