#include "radar_audio.hpp"
#include "ui_audio.hpp"
#include "godot/app.hpp"
#include "core/tracking.hpp"
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <set>

using namespace moonflight;
namespace godot {
namespace {
constexpr int sample_rate = 22050;
constexpr double two_pi = 6.28318530717958647692;

Ref<AudioStream> make_wav(const std::vector<float>& pcm) {
    PackedByteArray bytes;
    bytes.resize(int64_t(pcm.size() * 2));
    uint8_t* dst = bytes.ptrw();
    for (size_t i = 0; i < pcm.size(); ++i) {
        const float clamped = std::clamp(pcm[i], -1.f, 1.f);
        const int16_t s16 = int16_t(std::lround(clamped * 32767.f));
        dst[i * 2] = uint8_t(s16 & 0xff);
        dst[i * 2 + 1] = uint8_t((s16 >> 8) & 0xff);
    }
    Variant v = ClassDB::instantiate("AudioStreamWAV");
    auto* stream = Object::cast_to<AudioStream>(v.get_validated_object());
    if (!stream) return Ref<AudioStream>();
    stream->set("format", 1); // AudioStreamWAV::FORMAT_16_BITS
    stream->set("mix_rate", sample_rate);
    stream->set("stereo", false);
    stream->set("data", bytes);
    return Ref<AudioStream>(stream);
}

Ref<AudioStream> build_sweep_clip() {
    const int n = int(sample_rate * 0.055);
    std::vector<float> pcm(n, 0.f);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / sample_rate;
        const double attack = std::min(1., t / 0.004);
        const double env = attack * std::exp(-t / 0.016);
        pcm[i] = float(0.18 * env * std::sin(two_pi * 1280. * t));
    }
    return make_wav(pcm);
}

Ref<AudioStream> build_contact_clip() {
    const int n = int(sample_rate * 0.115);
    std::vector<float> pcm(n, 0.f);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / sample_rate;
        const bool second = t >= 0.048;
        const double lt = second ? (t - 0.048) : t;
        const double freq = second ? 1320. : 880.;
        const double attack = std::min(1., lt / 0.004);
        const double env = attack * std::exp(-lt / (second ? 0.026 : 0.018));
        pcm[i] = float(0.36 * env * (0.85 * std::sin(two_pi * freq * t) + 0.15 * std::sin(two_pi * freq * 2. * t)));
    }
    return make_wav(pcm);
}

Ref<AudioStream> build_warning_clip() {
    const int n = int(sample_rate * 0.190);
    std::vector<float> pcm(n, 0.f);
    for (int i = 0; i < n; ++i) {
        const double t = double(i) / sample_rate;
        double lt = -1.;
        if (t < 0.068) lt = t;
        else if (t >= 0.112 && t < 0.185) lt = t - 0.112;
        if (lt < 0.) continue;
        const double attack = std::min(1., lt / 0.004);
        const double release = std::min(1., std::max(0., (0.068 - lt) / 0.008));
        const double env = attack * release;
        pcm[i] = float(0.46 * env * (0.78 * std::sin(two_pi * 1520. * t) + 0.22 * std::sin(two_pi * 2280. * t)));
    }
    return make_wav(pcm);
}

struct RadarAudioState {
    std::array<Ref<AudioStream>, 3> clips; // 0=sweep, 1=contact/lock, 2=incoming warning
    std::array<AudioStreamPlayer2D*, 2> players{nullptr, nullptr};
    std::array<uint64_t, 2> player_ids{0, 0};
    bool initialized = false, attempted = false;
    std::string context;
    std::string last_lock_key;
    std::set<std::string> known_enemies;
    std::set<std::string> known_incoming;
    double clock = 0.;
    double next_sweep_at = 1.5;
    double next_warning_at = 0.;
    double next_contact_at = 0.;
    double sample_elapsed = 0.;
};

std::map<uint64_t, RadarAudioState> states;

bool ensure_ready(MoonFlightApp* app, RadarAudioState& state) {
    if (state.attempted) return state.initialized;
    state.attempted = true;
    state.clips[0] = build_sweep_clip();
    state.clips[1] = build_contact_clip();
    state.clips[2] = build_warning_clip();
    for (const auto& c : state.clips) if (c.is_null()) return false;
    for (size_t i = 0; i < state.players.size(); ++i) {
        auto* p = memnew(AudioStreamPlayer2D);
        p->set_name(String::utf8(("RadarAudioVoice" + std::to_string(i)).c_str()));
        p->set_max_polyphony(1);
        p->set_max_distance(100000.f);
        p->set_attenuation(0.f);
        p->set_panning_strength(0.f);
        app->add_child(p);
        state.players[i] = p;
        state.player_ids[i] = p->get_instance_id();
    }
    state.initialized = true;
    return true;
}

void silence(RadarAudioState& state) {
    for (auto* p : state.players) {
        if (p && p->is_playing()) p->stop();
    }
}

void play_cue(MoonFlightApp* app, RadarAudioState& state, size_t clip_index, double base_db, double volume) {
    if (!ensure_ready(app, state) || clip_index >= state.clips.size()) return;
    AudioStreamPlayer2D* chosen = nullptr;
    for (auto* p : state.players) {
        if (p && !p->is_playing()) { chosen = p; break; }
    }
    if (!chosen) chosen = state.players[clip_index == 2 ? 1 : 0];
    if (!chosen) return;
    const double gain_db = base_db + 20. * std::log10(std::max(0.001, volume));
    chosen->stop();
    chosen->set_global_position(app->get_viewport_rect().size * .5f);
    chosen->set_stream(state.clips[clip_index]);
    chosen->set_volume_db(float(std::clamp(gain_db, -48., -3.)));
    chosen->play();
}
}

void update_radar_audio(MoonFlightApp* app, double real_dt) {
    if (!app) return;
    auto& state = states[app->get_instance_id()];
    const double dt = std::isfinite(real_dt) ? std::clamp(real_dt, 0., 0.25) : 0.;
    state.clock += dt;
    state.sample_elapsed += dt;

    const double volume = effects_volume(app->preferences);
    const bool in_flight = app->started && app->page == "flight" && app->sim && !app->sim->paused && app->sim->player() != nullptr;
    const bool active = in_flight && app->window_focused && volume > 0.;
    if (!active) {
        silence(state);
        return;
    }
    const auto* ship = app->sim->player();
    const bool radar_on = radar_observations_available(*ship);
    const std::string ctx = ship->id + ":" + std::to_string(reinterpret_cast<uintptr_t>(app->sim.get()));
    if (ctx != state.context) {
        state.context = ctx;
        state.known_enemies.clear();
        state.known_incoming.clear();
        state.last_lock_key = text(ship->runtime, "radarLockKey");
        state.next_sweep_at = state.clock + 2.0;
        state.next_warning_at = state.clock;
        state.next_contact_at = state.clock;
        if (radar_on) {
            for (const auto& c : known_contacts(*app->sim)) {
                const auto k = text(c, "key");
                if (flag(c, "enemy") || text(c, "faction") == "enemy") state.known_enemies.insert(k);
                if (text(c, "kind") == "missile" && flag(c, "incoming")) state.known_incoming.insert(k);
            }
        }
        return;
    }
    if (!radar_on) {
        silence(state);
        return;
    }
    if (state.sample_elapsed < 0.08) return;
    state.sample_elapsed = 0.;

    std::set<std::string> current_enemies, current_incoming;
    bool new_incoming = false, urgent_incoming = false, new_enemy = false;
    for (const auto& c : known_contacts(*app->sim)) {
        const auto k = text(c, "key");
        const bool is_enemy = flag(c, "enemy") || text(c, "faction") == "enemy";
        if (is_enemy) {
            current_enemies.insert(k);
            if (!state.known_enemies.count(k)) new_enemy = true;
        }
        if (text(c, "kind") == "missile" && !flag(c, "friendly") && flag(c, "incoming")) {
            current_incoming.insert(k);
            if (!state.known_incoming.count(k)) new_incoming = true;
            if (number(c, "distanceKm", 1e9) <= 25.) urgent_incoming = true;
        }
    }
    state.known_enemies = std::move(current_enemies);
    state.known_incoming = std::move(current_incoming);

    const std::string lock_key = text(ship->runtime, "radarLockKey");
    const bool new_lock = !lock_key.empty() && lock_key != state.last_lock_key;
    state.last_lock_key = lock_key;

    if ((new_incoming || urgent_incoming) && state.clock >= state.next_warning_at) {
        play_cue(app, state, 2, -9., volume);
        state.next_warning_at = state.clock + (new_incoming ? 1.1 : 2.1);
        state.next_sweep_at = std::max(state.next_sweep_at, state.clock + 2.8);
    } else if ((new_lock || new_enemy) && state.clock >= state.next_contact_at) {
        play_cue(app, state, 1, -12., volume);
        state.next_contact_at = state.clock + 0.65;
        state.next_sweep_at = std::max(state.next_sweep_at, state.clock + 2.5);
    } else if (state.clock >= state.next_sweep_at) {
        play_cue(app, state, 0, -21., volume);
        state.next_sweep_at = state.clock + 3.4;
    }
}

void reset_radar_audio(MoonFlightApp* app) {
    if (!app) return;
    auto it = states.find(app->get_instance_id());
    if (it == states.end()) return;
    silence(it->second);
    it->second.context.clear();
    it->second.known_enemies.clear();
    it->second.known_incoming.clear();
    it->second.last_lock_key.clear();
}

void clear_radar_audio(MoonFlightApp* app) {
    if (!app) return;
    auto it = states.find(app->get_instance_id());
    if (it == states.end()) return;
    for (size_t i = 0; i < it->second.players.size(); ++i) {
        if (auto* node = Object::cast_to<AudioStreamPlayer2D>(ObjectDB::get_instance(it->second.player_ids[i]))) {
            node->stop();
            if (node->get_parent()) node->get_parent()->remove_child(node);
            memdelete(node);
        }
        it->second.players[i] = nullptr;
        it->second.player_ids[i] = 0;
    }
    states.erase(it);
}
}
