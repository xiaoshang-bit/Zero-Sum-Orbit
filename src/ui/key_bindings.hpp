#pragma once
#include "core/common.hpp"
#include <godot_cpp/classes/global_constants.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/variant/string.hpp>
#include <string>
#include <vector>

namespace godot {

struct KeyBindingSpec {
    const char* id;
    const char* label;
    const char* group;
    Key default_key;
};

inline const std::vector<KeyBindingSpec>& default_key_bindings() {
    static const std::vector<KeyBindingSpec> specs = {
        {"engine_toggle", "主发动机开关", "propulsion", KEY_SPACE},
        {"burn", "持续点火", "propulsion", KEY_W},
        {"brake", "姿态制动 / 减速", "propulsion", KEY_S},
        {"turn_left", "逆时针转向", "propulsion", KEY_A},
        {"turn_right", "顺时针转向", "propulsion", KEY_D},
        {"rcs_forward", "RCS 向前平移", "propulsion", KEY_I},
        {"rcs_backward", "RCS 向后平移", "propulsion", KEY_K},
        {"rcs_left", "RCS 向左平移", "propulsion", KEY_J},
        {"rcs_right", "RCS 向右平移", "propulsion", KEY_L},
        {"throttle_up", "增大节流阀", "propulsion", KEY_SHIFT},
        {"throttle_down", "减小节流阀", "propulsion", KEY_CTRL},
        {"throttle_full", "满油门 (100%)", "propulsion", KEY_Z},
        {"throttle_zero", "关机归零 (0%)", "propulsion", KEY_X},
        {"pause", "暂停 / 继续", "system", KEY_P},
        {"toggle_map", "切换地图 / 飞船视角", "system", KEY_M},
        {"weapons", "武器与目标面板", "system", KEY_B},
        {"warp_up", "提高时间倍率", "system", KEY_PERIOD},
        {"warp_down", "降低时间倍率", "system", KEY_COMMA},
        {"cycle_ship", "切换控制飞船", "system", KEY_TAB},
        {"clear_screen", "清屏模式（隐藏界面）", "system", KEY_F2},
        {"delete_node", "删除选中机动节点", "system", KEY_DELETE},
        {"quicksave", "快速存档", "system", KEY_F5},
        {"quickload", "快速读档", "system", KEY_F9},
    };
    return specs;
}

inline moonflight::Json default_key_bindings_json() {
    moonflight::Json result = moonflight::Json::object();
    for (const auto& spec : default_key_bindings()) {
        result[spec.id] = int64_t(spec.default_key);
    }
    return result;
}

inline Key bound_key(const moonflight::Json& preferences, const char* action_id) {
    if (preferences.is_object()) {
        auto it = preferences.find("keyBindings");
        if (it != preferences.end() && it->is_object()) {
            auto found = it->find(action_id);
            if (found != it->end() && found->is_number_integer()) {
                const int64_t raw = found->get<int64_t>();
                if (raw > 0) return Key(raw);
            }
        }
    }
    for (const auto& spec : default_key_bindings()) {
        if (std::string(spec.id) == action_id) return spec.default_key;
    }
    return KEY_NONE;
}

inline bool key_matches_binding(const moonflight::Json& preferences, const char* action_id, Key code) {
    const Key configured = bound_key(preferences, action_id);
    if (configured != KEY_NONE && code == configured) return true;
    // Preserve standard secondary aliases only when the action is still on its default key.
    for (const auto& spec : default_key_bindings()) {
        if (std::string(spec.id) != action_id) continue;
        if (configured != spec.default_key) return false;
        if (std::string(action_id) == "burn") return code == KEY_UP;
        if (std::string(action_id) == "brake") return code == KEY_DOWN;
        if (std::string(action_id) == "turn_left") return code == KEY_LEFT;
        if (std::string(action_id) == "turn_right") return code == KEY_RIGHT;
        if (std::string(action_id) == "warp_up") return code == KEY_BRACKETRIGHT;
        if (std::string(action_id) == "warp_down") return code == KEY_BRACKETLEFT;
        if (std::string(action_id) == "delete_node") return code == KEY_BACKSPACE;
        return false;
    }
    return false;
}

inline String key_display_name(Key code) {
    switch (code) {
        case KEY_SPACE: return String("Space");
        case KEY_SHIFT: return String("Shift");
        case KEY_CTRL: return String("Ctrl");
        case KEY_ALT: return String("Alt");
        case KEY_TAB: return String("Tab");
        case KEY_ENTER: return String("Enter");
        case KEY_BACKSPACE: return String("Backspace");
        case KEY_DELETE: return String("Delete");
        case KEY_PERIOD: return String(".");
        case KEY_COMMA: return String(",");
        case KEY_BRACKETLEFT: return String("[");
        case KEY_BRACKETRIGHT: return String("]");
        case KEY_UP: return String("Up");
        case KEY_DOWN: return String("Down");
        case KEY_LEFT: return String("Left");
        case KEY_RIGHT: return String("Right");
        default: break;
    }
    if (auto* os = OS::get_singleton()) {
        const String label = os->get_keycode_string(code);
        if (!label.is_empty()) return label;
    }
    return String::num_int64(int64_t(code));
}

} // namespace godot
