#include "core/navigation.hpp"
#include "core/simulation.hpp"
#include "core/systems.hpp"
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace moonflight;

static void check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

int main(int argc, char** argv) {
    try {
        const std::string data_dir = argc > 1 ? argv[1] : "godot/data";
        Catalog catalog;
        catalog.load(data_dir);

        // Manual slow-motion selections take effect immediately in both
        // directions and keep the ordinary flight controls available.
        {
            Simulation sim(&catalog);
            sim.reset(catalog.presets.at(0), false);
            sim.settings["realtimeBudget"] = false;
            sim.engine_latched = true;
            sim.throttle = .2;
            sim.input_turn = .1;
            for (double w : {.1, .5, 1., .5, .1, 1.}) {
                sim.set_warp_request(w);
                check(sim.warp == w && !sim.player_controls_locked(), "manual slow warp keeps controls unlocked");
                check(sim.engine_latched && sim.throttle == .2 && sim.input_turn == .1,
                      "manual slow warp preserves pilot commands");
                const double before = sim.time;
                sim.tick(.02);
                check(std::abs((sim.time - before) / .02 - w) < 1e-9,
                      "manual slow warp applies its selected multiplier without an easing ramp");
            }
        }

        // 1. High-warp control lock (>10x), inertial coast, and instant unlock back to <=10x.
        {
            Simulation sim(&catalog);
            sim.systems_step = update_systems;
            sim.reset(catalog.presets.at(0), true);
            sim.engine_latched = true;
            sim.throttle = 0.8;
            sim.mode = "prograde";
            sim.input_turn = 1.0;
            sim.player()->state.omega = 0.35;

            sim.set_warp_request(100.0);
            check(sim.player_controls_locked(), "100x must lock player controls");
            check(!sim.engine_latched && sim.throttle == 0.0 && sim.input_turn == 0.0 && sim.mode == "manual" &&
                      std::abs(sim.player()->state.omega) < 1e-12,
                  "100x must clear active pilot controls, stop spin, and keep ship still");

            const double t0 = sim.time;
            const double fuel0 = number(sim.player()->stats, "fuelKg");
            sim.tick(0.016);
            check(sim.time - t0 >= 1.5 && !sim.physics_limited,
                  "100x Kepler coast advances full frame duration without physics limit");
            check(std::abs(number(sim.player()->stats, "fuelKg") - fuel0) < 1e-9,
                  "100x inertial coast burns zero fuel");
            check(sim.player()->runtime.value("lastRcsJets", Json::array()).empty(),
                  "100x inertial coast fires zero RCS jets");

            sim.set_warp_request(10.0);
            sim.tick(0.016);
            check(!sim.player_controls_locked(), "lowering warp to 10x immediately unlocks controls");
            check(sim.actual_warp >= 9.5 && sim.actual_warp <= 10.5, "10x runs at ~10x");
        }

        // 2. Extreme warp (1000x, 10000x, 100000x, 1000000x) with nuclear heavy cruiser:
        //    zero orbital energy drift, zero false reactor overheating, full requested speed.
        {
            Simulation sim(&catalog);
            sim.systems_step = update_systems;
            sim.reset(catalog.presets.at(5), true); // Heavy nuclear cruiser + 6 NPC ships
            const auto initial_orbit = orbital_elements(sim.player()->state, primary_body(sim.player()->state));
            const double a0 = number(initial_orbit, "a");

            for (double w : {1000.0, 10000.0, 100000.0, 1000000.0}) {
                sim.set_warp_request(w);
                const double before = sim.time;
                sim.tick(0.016);
                const double advanced = sim.time - before;
                if (advanced < w * 0.012) {
                    std::cerr << "DIAG w=" << w << " advanced=" << advanced
                              << " actual_warp=" << sim.actual_warp
                              << " warp=" << sim.warp
                              << " limit=" << sim.warp_limit()
                              << " reason=" << sim.warp_limit_reason()
                              << " physics_limited=" << sim.physics_limited
                              << " perf=" << sim.settings.value("lastPerformanceMs", Json::object()).dump() << "\n";
                    for (auto& sh : sim.ships) {
                        const double d = std::hypot(sh.state.x - sim.player()->state.x, sh.state.y - sim.player()->state.y);
                        int runaways = 0, leaks = 0;
                        double maxT = 0;
                        std::string hotPart;
                        for (const auto& p : sh.parts) {
                            if (flag(p, "thermalRunaway")) ++runaways;
                            if (number(p, "leakKgS") > 0) ++leaks;
                            double tk = number(p, "temperatureK", 285);
                            if (tk > maxT) { maxT = tk; hotPart = text(p, "typeId"); }
                        }
                        std::cerr << "  ship " << sh.id << " faction=" << sh.faction << " dist=" << d
                                  << " cmd=" << number(sh.runtime, "commandThrottle")
                                  << " nav=" << flight_navigation_control(sim, sh, 100.0).dump()
                                  << " maxT=" << maxT << "(" << hotPart << ")"
                                  << " runaways=" << runaways << " leaks=" << leaks
                                  << "\n";
                        for (const auto& p : sh.parts) {
                            if (flag(p, "destroyed")) continue;
                            double tk = number(p, "temperatureK", 285);
                            if (tk > 380) {
                                std::cerr << "    hot part " << text(p, "typeId") << " T=" << tk << " cat=" << text(catalog.definition(p), "category") << "\n";
                            }
                        }
                    }
                    check(false, "high warp must achieve requested multiplier in open orbit");
                }
                check(!sim.player()->crashed, "healthy nuclear cruiser must not crash or melt at extreme warp");
                for (const auto& part : sim.player()->parts) {
                    if (flag(part, "destroyed")) {
                        throw std::runtime_error("healthy ship part destroyed during high-warp coast: " + text(part, "typeId"));
                    }
                }
            }
            const auto after_orbit = orbital_elements(sim.player()->state, primary_body(sim.player()->state));
            const double a1 = number(after_orbit, "a");
            check(std::abs(a1 - a0) / std::max(1.0, std::abs(a0)) < 1e-6,
                  "Kepler coast preserves orbital semi-major axis");
        }

        // 3. Crash-orbit caps warp to 1x, AI/KKV physics windows cap to 10x.
        {
            Simulation sim(&catalog);
            sim.systems_step = update_systems;
            sim.reset(catalog.presets.at(0), false);

            // Put player into sub-orbital crash trajectory
            auto* own = sim.player();
            const auto earth = body("earth", sim.time);
            own->state.x = earth.x + earth.r + 300.0;
            own->state.y = earth.y;
            own->state.vx = earth.vx;
            own->state.vy = earth.vy + 2.0; // far below orbital speed -> periapsis inside Earth
            sim.set_warp_request(1000.0);
            check(sim.warp_limit_reason() == "crash-orbit" && sim.warp_limit() == 1.0,
                  "sub-orbital crash trajectory must cap warp to 1x");
            sim.tick(0.016);
            check(sim.warp == 1.0 && !sim.player_controls_locked(),
                  "crash-orbit tick must clamp requested warp back to 1x and keep controls unlocked");

            // Policy flags for AI attack, AI maneuver, incoming KKV, KKV physics
            sim.reset(catalog.presets.at(0), false);
            for (const auto& [field, expected_reason] : std::vector<std::pair<std::string, std::string>>{
                     {"aiAttack", "ai-attack"},
                     {"aiManeuver", "ai-maneuver"},
                     {"incomingKkv", "incoming-kkv"},
                     {"aiKkvPhysics", "kkv-physics"}}) {
                sim.settings["warpPolicy"] = {{field, true}};
                sim.set_warp_request(1000.0);
                check(sim.warp_limit_reason() == expected_reason && sim.warp_limit() == 10.0,
                      "combat/KKV policy window must cap warp to 10x");
                sim.tick(0.016);
                check(sim.warp == 10.0 && !sim.player_controls_locked(),
                      "combat/KKV tick must return warp to 10x and unlock controls");
            }
            // 4. Enemy radar attack-solution preparation (before active==true) must drop warp to <=10x
            //    when within engagement preparation range (<=450 km), while distant radar contact (>450 km) does not lock warp;
            //    AI rendezvous coast unlocks >10x; KKV mid-course coast unlocks >10x while ejection/terminal locks <=10x.
            sim.reset(catalog.presets.at(0), true);
            Ship* enemy = nullptr;
            for (auto& sh : sim.ships) if (sh.faction == "enemy") { enemy = &sh; break; }
            check(enemy != nullptr, "default fleet contains an enemy ship");
            enemy->runtime["combatAI"]["eligible"] = true;
            enemy->runtime["combatAI"]["active"] = false;
            enemy->runtime["combatAI"]["contactSinceS"] = sim.time;
            enemy->runtime["combatAI"]["targetKey"] = "ship:" + sim.player_id;
            sim.set_warp_request(1000.0);
            check(sim.warp_limit() == 1e6, "distant enemy (>450 km) without active attack must not lock warp");
            enemy->state = sim.player()->state;
            enemy->state.x += 200.0;
            check(sim.warp_limit_reason() == "ai-attack" && sim.warp_limit() == 10.0,
                  "enemy preparing attack solution within 450 km must cap warp to 10x");

            // AI rendezvous coasting -> allows high warp (>10x); burning -> caps to 10x.
            enemy->runtime["combatAI"]["active"] = true;
            enemy->runtime["combatAI"]["contactSinceS"] = -1.0;
            enemy->runtime["combatAI"]["phase"] = "positioning";
            enemy->runtime["combatAI"]["nextLaunchS"] = sim.time + 500.0;
            enemy->runtime["rendezvous"] = {{"active", true}, {"tacticalAI", true}, {"targetKey", "ship:" + sim.player_id}, {"phase", "coast"}, {"commandThrottle", 0.0}};
            check(sim.warp_limit() == 1e6, "tactical AI inertial coast must permit high warp");
            enemy->runtime["rendezvous"]["phase"] = "transfer";
            enemy->runtime["rendezvous"]["commandThrottle"] = 0.8;
            check(sim.warp_limit() == 10.0 && sim.warp_limit_reason() == "ai-maneuver",
                  "tactical AI active transfer burn must cap warp to 10x");
            enemy->runtime.erase("rendezvous");
            enemy->runtime["combatAI"]["active"] = false;

            // KKV mid-course coast (>20 km, tca > 22 s, motor off) allows high warp;
            // KKV ejection / terminal approach locks <=10x.
            State far_kkv = sim.player()->state;
            far_kkv.x += 500.0;
            far_kkv.vx -= 2.0; // tca ~250 s
            sim.projectiles.push_back({
                {"id", "w-test-kkv"}, {"kind", "basic"}, {"kkvSizeId", "basic"}, {"ownerId", enemy->id}, {"ownerFaction", "enemy"},
                {"targetId", "ship:" + sim.player_id}, {"targetKey", "ship:" + sim.player_id},
                {"status", "guided"}, {"guidancePhase", "inertial"}, {"propulsionPhase", "coast"},
                {"burning", false}, {"rcsBurning", false}, {"irLocked", false}, {"seekerAcquired", false},
                {"interceptPlan", {{"burnLeftMS", 0.0}, {"replanAt", sim.time + 40.0}}},
                {"state", state_to_json(far_kkv)}
            });
            check(sim.warp_limit() == 1e6, "remote mid-course coasting KKV must permit high warp");
            sim.projectiles.back()["status"] = "ejecting";
            sim.projectiles.back()["guidancePhase"] = "ejecting";
            check(sim.warp_limit() == 10.0, "ejecting KKV must cap warp to 10x");
            sim.projectiles.back()["status"] = "guided";
            sim.projectiles.back()["guidancePhase"] = "inertial";
            State close_kkv = sim.player()->state;
            close_kkv.x += 12.0;
            close_kkv.vx -= 1.0; // dist 12 km, tca 12 s
            sim.projectiles.back()["state"] = state_to_json(close_kkv);
            check(sim.warp_limit() == 10.0 && sim.warp_limit_reason() == "incoming-kkv",
                  "incoming terminal KKV within 20 km / 22 s must cap warp to 10x");
        }

        std::cout << "test_warp_policy PASSED\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "test_warp_policy FAILED: " << error.what() << "\n";
        return 1;
    }
}
