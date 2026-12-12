#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>

namespace moonflight {
namespace compact_detail {
inline std::string trim_fraction(std::string value){
    const auto exponent=value.find_first_of("eE"),end=exponent==std::string::npos?value.size():exponent;
    if(value.substr(0,end).find('.')==std::string::npos)return value;
    auto keep=end;while(keep>0&&value[keep-1]=='0')--keep;if(keep>0&&value[keep-1]=='.')--keep;
    value.erase(keep,end-keep);return value;
}
inline std::string scientific(double value,int digits){
    std::ostringstream stream;stream.imbue(std::locale::classic());stream<<std::scientific<<std::setprecision(std::clamp(digits,2,6))<<value;return trim_fraction(stream.str());
}
struct Number {std::string text;unsigned group=0;};
inline Number format(double value,int digits){
    if(!std::isfinite(value))return {u8"\u2014",0};
    digits=std::clamp(digits,0,8);if(value==0)value=0; // Suppress signed zero.
    double scaled=value;unsigned group=0;
    while(std::abs(scaled)>=1000&&group<6){scaled/=1000;++group;}
    if(std::abs(scaled)>=1000)return {scientific(value,digits),0};
    int precision=group?std::clamp(digits,1,2):digits;
    double factor=std::pow(10.,precision),rounded=std::round(scaled*factor)/factor;
    if(std::abs(rounded)>=1000){
        if(group==6)return {scientific(value,digits),0};
        ++group;scaled/=1000;precision=std::clamp(digits,1,2);factor=std::pow(10.,precision);rounded=std::round(scaled*factor)/factor;
    }
    if(!group&&value!=0&&rounded==0){
        const double required=std::max(double(digits),2-std::floor(std::log10(std::abs(value))));
        if(required>8)return {scientific(value,digits),0};
        precision=int(required);rounded=value;
    }
    if(rounded==0)rounded=0;
    std::ostringstream stream;stream.imbue(std::locale::classic());stream<<std::fixed<<std::setprecision(precision)<<rounded;
    return {group?trim_fraction(stream.str()):stream.str(),group};
}
inline const std::array<const char*,7>& suffixes(){static const std::array<const char*,7> values={"","K","M","G","T","P","E"};return values;}
}

// Display only. Callers keep canonical doubles for physics, input and exports.
inline std::string compact_number(double value,int digits=2){const auto formatted=compact_detail::format(value,digits);return formatted.text+compact_detail::suffixes()[formatted.group];}

inline std::string compact_unit_value(double value,const std::string& unit,int digits=2){
    const auto formatted=compact_detail::format(value,digits);
    // Match complete known units. A bare m/min, a selected km, or a Celsius
    // value must never be guessed to be a milli-prefix or converted again.
    static const std::array<const char*,7> prefixes={"","k","M","G","T","P","E"};
    for(const auto* base:{"W","J","Wh","N","Pa",u8"N\u00b7m",u8"W/m\u00b2","J/kg","J/K","K"})for(unsigned prefix=0;prefix<prefixes.size();++prefix){
        if(unit!=std::string(prefixes[prefix])+base)continue;
        const auto total=prefix+formatted.group;
        if(total<prefixes.size())return formatted.text+" "+prefixes[total]+base;
        return compact_detail::scientific(value,digits)+" "+unit;
    }
    return formatted.text+compact_detail::suffixes()[formatted.group]+(unit.empty()?"":" "+unit);
}
}
