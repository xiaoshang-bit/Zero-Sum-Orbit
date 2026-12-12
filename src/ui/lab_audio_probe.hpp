#pragma once
#include "core/common.hpp"
namespace godot {
class MoonFlightApp;
class String;
bool apply_lab_audio_probe(MoonFlightApp&,const String&);
void tick_lab_audio_probe(MoonFlightApp*,double);
void clear_lab_audio_probe(MoonFlightApp*);
}
