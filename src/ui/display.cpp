#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include <sstream>
#include <iomanip>
using namespace moonflight;
namespace godot {
static String u(const std::string& s){return String::utf8(s.c_str());}
std::string MoonFlightApp::chosen_unit(const std::string& base) const{
    std::string selected=base;if(base=="m"||base=="cm"||base=="mm"||base=="km")selected=text(preferences,"lengthUnit","auto");else if(base=="m/s"||base=="km/s"||base=="km/h")selected=text(preferences,"speedUnit","auto");else if(base=="K"||base=="°C"||base=="°F")selected=text(preferences,"temperatureUnit","K");return selected=="auto"?base:selected;
}
double MoonFlightApp::convert_unit(double v,const std::string& from,const std::string& to) const{
    if(from==to)return v;auto temp=[](const std::string& s){return s=="K"||s=="°C"||s=="°F";};if(temp(from)&&temp(to)){double k=from=="K"?v:from=="°C"?v+273.15:(v-32)/1.8+273.15;return to=="K"?k:to=="°C"?k-273.15:(k-273.15)*1.8+32;}
    static const std::map<std::string,double> factors{{"m",1},{"cm",.01},{"mm",.001},{"km",1000},{"m/s",1},{"km/s",1000},{"km/h",1./3.6}};auto a=factors.find(from),b=factors.find(to);return a!=factors.end()&&b!=factors.end()?v*a->second/b->second:v;
}
String MoonFlightApp::unit_value(double v,const std::string& base,int digits) const{const auto unit=chosen_unit(base);return u(compact_unit_value(convert_unit(v,base,unit),unit,digits));}
String MoonFlightApp::money_value(double usd) const{auto currency=text(preferences,"currency","CNY");double rate=currency=="CNY"?7:currency=="EUR"?.9:currency=="RUB"?90:1;return u(currency+" "+compact_number(usd*rate,2));}
double MoonFlightApp::canonical_input(double v,String field) const{String stored=get_meta("input_units_"+field.sha256_text(),String());if(stored.is_empty())return v;auto units=Json::parse(stored.utf8().get_data());return convert_unit(v,units[1].get<std::string>(),units[0].get<std::string>());}
void MoonFlightApp::set_spin_canonical(SpinBox* spin,String field,double value){if(!spin)return;String stored=get_meta("input_units_"+field.sha256_text(),String());if(!stored.is_empty()){auto units=Json::parse(stored.utf8().get_data());value=convert_unit(value,units[0].get<std::string>(),units[1].get<std::string>());}spin->set_value(value);}
}
