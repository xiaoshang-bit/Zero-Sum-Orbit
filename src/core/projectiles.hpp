#pragma once
#include "common.hpp"
namespace moonflight {
inline bool ballistic_round(const Json& p){auto kind=text(p,"kind");return kind=="bullet"||kind=="railgun";}
inline bool selectable_projectile(const Json& p){auto kind=text(p,"kind"),status=text(p,"status");return kind!="bullet"&&kind!="railgun"&&kind!="fragment-piece"&&status!="spent"&&status!="expired";}
}
