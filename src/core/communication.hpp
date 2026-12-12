#pragma once
#include "common.hpp"
#include <cmath>

namespace moonflight {
// A low-rate S-band command/telemetry channel. Gain is the effective gain of
// an automatically pointed terminal; pointing/acquisition dynamics are not a
// simulated scan. RF output is distinct from the existing DC electrical load.
struct CommunicationTerminal {
    double frequency_hz=0,transmit_w=0,gain_dbi=0,noise_k=0,data_bps=0;
    double required_ebn0_db=7,loss_db=1.5,reserve_db=3;
};
inline CommunicationTerminal communication_terminal(const Json& d){
    return {number(d,"communicationFrequencyHz"),number(d,"communicationTransmitW"),
      number(d,"communicationGainDbi"),number(d,"communicationNoiseK"),
      number(d,"communicationDataRateBps"),number(d,"communicationEbNoDb",7),
      number(d,"communicationLossDb",1.5),number(d,"communicationMarginDb",3)};
}
inline bool valid_communication_terminal(const CommunicationTerminal& t){
    return std::isfinite(t.frequency_hz)&&t.frequency_hz>0&&
      std::isfinite(t.transmit_w)&&t.transmit_w>0&&std::isfinite(t.gain_dbi)&&
      std::isfinite(t.noise_k)&&t.noise_k>0&&std::isfinite(t.data_bps)&&t.data_bps>0&&
      std::isfinite(t.required_ebn0_db)&&std::isfinite(t.loss_db)&&t.loss_db>=0&&
      std::isfinite(t.reserve_db)&&t.reserve_db>=0;
}
inline CommunicationTerminal ground_communication_terminal(){return {2.2e9,20000,63,25,1024,7,1.5,3};}
// Integral missile transceiver, including its own finite return-link budget.
inline CommunicationTerminal missile_communication_terminal(){return {2.2e9,2,6,500,128,7,1.5,3};}
struct CommunicationBudget {
    bool connected=false;
    double range_km=0,margin_db=-300,received_ab_dbw=-300,received_ba_dbw=-300;
};
namespace communication_detail {
// Only terminal-value arithmetic belongs here. Position, availability, power,
// occlusion and the final connection decision are never cached.
struct Coefficients {
    bool valid=false;
    double tx_a=0,tx_b=0,need_a=0,need_b=0,scale=0,range_km=0;
};
inline Coefficients prepare(const CommunicationTerminal& a,const CommunicationTerminal& b){
    Coefficients out;
    if(!valid_communication_terminal(a)||!valid_communication_terminal(b)||
       std::abs(a.frequency_hz/b.frequency_hz-1)>1e-6)return out;
    constexpr double k=1.380649e-23,c=299792458.;
    const double common=a.gain_dbi+b.gain_dbi-a.loss_db-b.loss_db;
    const double tx_a=10*std::log10(a.transmit_w)+common,tx_b=10*std::log10(b.transmit_w)+common;
    const double need_a=10*std::log10(k*a.noise_k*a.data_bps)+a.required_ebn0_db+a.reserve_db;
    const double need_b=10*std::log10(k*b.noise_k*b.data_bps)+b.required_ebn0_db+b.reserve_db;
    const double permitted_loss=std::min(tx_a-need_b,tx_b-need_a);
    // Friis spreading is inverse-square. A 1 m floor only avoids a singular
    // co-located far-field approximation; it never extends a distant link.
    const double scale=c/(4*PI*a.frequency_hz)/1000;
    out.range_km=scale*std::pow(10.,permitted_loss/20);
    if(!std::isfinite(out.range_km)){out.range_km=0;return out;}
    out.valid=true;out.tx_a=tx_a;out.tx_b=tx_b;out.need_a=need_a;out.need_b=need_b;out.scale=scale;
    return out;
}
} // namespace communication_detail
inline CommunicationBudget communication_budget(const CommunicationTerminal& a,const CommunicationTerminal& b,double distance_km){
    CommunicationBudget out;
    if(!std::isfinite(distance_km)||distance_km<0)return out;
    const auto values=communication_detail::prepare(a,b);
    if(!values.valid)return out;
    out.range_km=values.range_km;
    const double path_loss=20*std::log10(std::max(.001,distance_km)/values.scale);
    out.received_ab_dbw=values.tx_a-path_loss;out.received_ba_dbw=values.tx_b-path_loss;
    out.margin_db=std::min(out.received_ab_dbw-values.need_b,out.received_ba_dbw-values.need_a);
    out.connected=out.margin_db>=-1e-10;
    return out;
}
} // namespace moonflight
