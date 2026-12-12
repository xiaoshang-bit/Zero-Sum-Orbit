#pragma once
#include "core/common.hpp"
namespace godot {
class MoonFlightApp;
void update_armor_audio(MoonFlightApp*,double real_dt);
void prewarm_armor_audio(MoonFlightApp*);
void clear_armor_audio(MoonFlightApp*);
void reset_armor_audio_context(MoonFlightApp*);
void prime_laboratory_audio(MoonFlightApp*);
moonflight::Json armor_audio_diagnostics(MoonFlightApp*);
moonflight::Json armor_audio_self_test(MoonFlightApp*);
moonflight::Json laboratory_audio_self_test(MoonFlightApp*);
}
