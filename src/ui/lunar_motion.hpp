#pragma once
#include <godot_cpp/classes/control.hpp>
#include <map>
#include <vector>

namespace godot {
class LunarMotion : public Node {
    GDCLASS(LunarMotion, Node);
    enum Cue { Enter, Exit, Focus, Blur, Down, Up };
    struct Feedback {
        bool hover=false, focus=false, down=false;
        float light=0, pressure=0;
    };
    struct Entrance {
        uint64_t id;
        Color original;
    };
    std::map<uint64_t,Feedback> feedback;
    std::vector<Entrance> entering;
    String last_page, last_section;
    float elapsed=0;
    void play_click(bool toggle);
    void attach(Node* node);
    void signal_cue(int64_t id,int64_t cue);
    void forget(int64_t id);
    void draw_accent(int64_t id);
protected:
    static void _bind_methods() {}
public:
    bool verify_button(Control* button);
    void _ready() override;
    void _process(double delta) override;
    void present(Control* screen,const String& page,const String& section);
};
}
