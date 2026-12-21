#pragma once
#include <godot_cpp/classes/control.hpp>
#include <vector>

namespace godot {
class LunarMotion : public Node {
    GDCLASS(LunarMotion, Node);
    struct Entrance {
        uint64_t id;
        Color original;
    };
    std::vector<Entrance> entering;
    String last_page, last_section;
    float elapsed=0;
    void play_click(bool toggle);
    void attach(Node* node);
    void button_down(int64_t id);
protected:
    static void _bind_methods() {}
public:
    bool verify_button(Control* button);
    void _ready() override;
    void _process(double delta) override;
    void present(Control* screen,const String& page,const String& section);
};
}
