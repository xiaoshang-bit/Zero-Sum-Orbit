#pragma once
#include <godot_cpp/variant/callable.hpp>

namespace godot {
class Control;
class LineEdit;
class Node;
class SpinBox;

// Changed receives a double/String. Begin/end take no arguments and delimit a
// focused typing session, allowing model owners to make one undo transaction.
// The helper owns the widget's change/submit wiring; do not also connect the
// same model callback directly to value_changed/text_changed/text_submitted.
void wire_live_spin(SpinBox*,const Callable& changed,const Callable& begin=Callable(),const Callable& end=Callable());
void wire_live_text(LineEdit*,const Callable& changed,const Callable& begin=Callable(),const Callable& end=Callable());
bool live_input_dispatching();
Control* live_input_source();
bool live_input_editing(Control*);
// End active sessions before changing pages/replacing their controls. Values
// already accepted remain applied; incomplete numeric buffers revert visually.
void finish_live_inputs(Node* root);
}
