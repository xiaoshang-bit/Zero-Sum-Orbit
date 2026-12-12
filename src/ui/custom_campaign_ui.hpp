#pragma once
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;
void build_custom_campaign(MoonFlightApp&);
bool custom_campaign_action(MoonFlightApp&,const String&);
bool custom_campaign_option(MoonFlightApp&,int64_t,const String&);
bool custom_campaign_numeric(MoonFlightApp&,double,const String&);
}
