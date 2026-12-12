#pragma once
#include <string>
namespace godot {
class MoonFlightApp;
class InputEvent;
// Explicit CLI fixtures for geometry, procedural material input, node shortcuts and copy/Boolean workflows.
// Tick once per _process, after ordinary UI work.
bool apply_designer_interaction_fixture(MoonFlightApp&,const std::string& kind);
void tick_designer_interaction_test(MoonFlightApp*);
// Only active explicit CLI fixtures isolate hardware pointer noise.
bool designer_interaction_suppresses_pointer(MoonFlightApp*,InputEvent*);
}
