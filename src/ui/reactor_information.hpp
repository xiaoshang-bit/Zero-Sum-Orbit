#pragma once
#include "core/reactor.hpp"
#include "compact_numbers.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
inline String reactor_state_caption(const moonflight::Json& p){
    using namespace moonflight;auto status=text(p,"reactorStatus",flag(p,"enabled",true)?"cold":"shutdown");
    return String::utf8(status=="running"?"运行":status=="cold"?"未运行 / 冷堆":status=="shutdown"?"正常停堆":status=="breached"?"壳体击穿 / 急停":status=="destroyed"?"已毁 / 残余热源":"故障急停");
}
inline String reactor_information(const moonflight::Json& p,const moonflight::Json& d){
    using namespace moonflight;if(!is_fission_reactor(d))return {};
    auto u=[](const char* s){return String::utf8(s);};
    auto n=[](double value,int digits){return String::utf8(compact_number(value,digits).c_str());};
    String out=u("核反应堆：")+reactor_state_caption(p)+u("\n电输出 ")+n(number(p,"lastGeneratorPowerW",reactor_electrical_power(p,d))/1000,2)+u(" / ")+n(number(d,"ratedGenerationW")/1000,0)+u(" kWe");
    out+=u("\n裂变热功率 ")+String::utf8(compact_unit_value(number(p,"reactorFissionThermalW"),"W",2).c_str())+u(" · 衰变热 ")+String::utf8(compact_unit_value(reactor_decay_heat(p),"W",3).c_str());
    if(flag(p,"reactorCoolantLost"))out+=u("\n传热系统受损，失去正常冷却。");
    if(flag(p,"reactorCoreExposed"))out+=u("\n堆芯包容结构受损。");
    if(flag(p,"reactorScrammed"))out+=u("\n故障停堆锁定；切换电源不能修复结构损伤。");
    return out;
}
}
