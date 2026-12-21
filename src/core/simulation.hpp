#pragma once
#include "catalog.hpp"
#include "orbit.hpp"
#include "time_warp.hpp"
#include <array>
#include <unordered_map>
namespace moonflight {
class StatsMutationScope;
enum class StatsMutationKind {charge,thermal,aim,definition};
struct Ship {
    std::string id,name,faction="friendly";State state;
    // Patched-conic reference frame used for gravity: "earth" (the original
    // barycentric two-body model), "sun", or a planet id. Stored in cppRuntime.
    std::string frame="earth";
    Json blueprint=Json::object(),parts=Json::array(),connections=Json::array(),stats=Json::object(),runtime=Json::object();
    bool crashed=false,ai=false;std::string target_id;double hold_angle=0;
    std::string connectivity_stamp;
    Json to_json() const;static Ship from_json(const Json&);
};
// A wreck retains its Ship container for material, inventory and collision physics.
inline bool is_orbital_debris(const Ship& ship){return flag(ship.runtime,"orbitalDebris");}
class Simulation {
public:
    Catalog* catalog;std::vector<Ship> ships;
    Json projectiles=Json::array(),debris=Json::array(),beams=Json::array(),nodes=Json::array(),events=Json::array(),settings=Json::object();
    std::string player_id="player",target_id="",controlled_kkv_id="",mode="hold",difficulty="normal";
    // Momentary inputs belong to the current pilot, not to the saved AI route.
    std::string pilot_attitude;
    double pilot_hold_angle=0;
    double time=0,warp=1,actual_warp=0,throttle=1,input_turn=0,input_axial=0,input_lateral=0;
    bool paused=true,engine_latched=false,fire_latched=false,executing=false,physics_limited=false;
    // True only while advance owns the world update. UI/direct part edits occur outside it.
    bool is_advancing=false;
    uint32_t rng_state=123456789,next_id=1;std::vector<State> prediction;
    std::function<void(Simulation&,double)> systems_step;
    explicit Simulation(Catalog*);
    // Low-level world construction preserves supplied stores and damage.
    void reset(const Json& blueprint,bool populate_fleet=true);
    // A genuinely new voyage starts from a full, undamaged design. Restore and
    // in-flight refit must never use this resource-resetting entry point.
    void start_flight(const Json& blueprint,bool populate_fleet=true);
    void restart(bool populate_fleet=true);
    void split_disconnected();
    void advance_local_vacuum(double dt);
    Ship* player();const Ship* player() const;
    Ship* ship(const std::string&);const Ship* ship(const std::string&) const;
    bool controllable(const Ship&) const;
    bool has_control_hardware(const Ship&) const;
    Json drive(const Ship&,double level=1,bool allow_empty=false) const;
    double remaining_dv(const Ship&) const;
    void tick(double real_dt);void advance(double simulation_dt);void refresh_prediction();
    // Time-warp policy is shared by the simulation loop and the flight HUD.
    // A high requested multiplier may still coast under orbital physics, but
    // it never leaves live pilot controls latched into the world.
    double warp_limit() const;
    std::string warp_limit_reason() const;
    bool player_controls_locked() const;
    bool pilot_override() const;
    void set_warp_request(double requested);
    void clear_player_controls();
    void split_ship(std::string ship_id,std::string part_id);
    void refit_player(const Json& blueprint);void switch_player(std::string id);
    Json editing_blueprint() const;
    Json scene_state() const;
    void set_scene_state(const Json& scene);
    void refresh_ship_stats(Ship& ship);
    void event(std::string message);uint32_t random_u32();double random01();
    Json save() const;void restore(const Json&);
    // Large synchronous breakups share an immutable parent appearance. The
    // public save still expands every record to its complete original source.
    uint64_t retain_debris_visual_source(Json source);
    const Json* debris_visual_source(const Json& piece) const;
    Json& edit_debris_visual_source(Json& piece);
    Json expanded_debris_records() const;
    void collect_debris_visual_sources();
    uint64_t debris_visual_epoch() const noexcept{return debris_visual_epoch_;}
    Json debris_visual_profile() const;
private:
    friend class StatsMutationScope;
    friend struct ReactorStatsReuseTestAccess;
    friend struct EngineThermalTestAccess;
    friend void update_systems(Simulation&,double);
    // Presentation sampling belongs to this world. Large fleets must not
    // invalidate every observer's 10 Hz sample when they exceed a cache cap.
    std::unordered_map<std::string,int64_t> radar_sample_buckets_;
    struct ControllerUnit {const Json* part=nullptr;double capacity=0;bool crew=false,probe=false,engine=false,rcs=false;};
    struct ControllerCache {
        const Json::array_t* array=nullptr;const Json* data=nullptr;size_t size=0;
        uint64_t epoch=UINT64_MAX;std::string ship_id;std::vector<ControllerUnit> units;
    };
    // Only internal advance phases borrow classified units. Public callbacks
    // and all idle/editing queries retain the unrestricted controller scan.
    mutable std::map<const Ship*,ControllerCache> controller_cache_;
    bool controller_cache_enabled_=false;
    struct MassPartState {
        const Json* definition=nullptr;
        double x=0,y=0,angle=0,fuel=0,charge=0,gun=0,infrared=0,laser=0;
        bool attached=true,destroyed=false,mirrored=false,electronics=false;
        bool operator==(const MassPartState& other) const;
    };
    struct MassPartGeometry {
        MassPartState input;bool ready=false,has_inertia=false;
        double dry=0,armor=0,armor_inertia=0,first=0,first_y=0,center_y=0,core_dry=0,inertia=0,shape_factor=0;
        std::vector<std::vector<Vec2d>> extent,collision;
    };
    struct MassCache {std::vector<MassPartState> inputs;std::vector<MassPartGeometry> geometry;Json value=Json::object();};
    mutable std::map<const Ship*,MassCache> mass_cache_;
    mutable uint64_t mass_epoch_=0;
    struct StatsPartState {
        const Json* definition=nullptr;
        std::array<double,15> values{};
        std::array<bool,6> flags{};
        bool operator==(const StatsPartState& other) const;
    };
    void prepare_controllers(const Ship&,const std::vector<StatsPartState>&) const;
    std::vector<const Json*> propulsion_parts(const Ship&,bool engines) const;
    struct StatsPartContribution {
        StatsPartState input;bool ready=false,write_solar_visibility=false;
        double x=0,y=0,theta=0,time=0,com_x=0,com_y=0;
        double base=0,output=0,waste=0,solar=0,weighted=0,capacity=0,temperature=0,solar_visibility=0;
    };
    struct ReactorStatsSnapshot {size_t index=0;Json part,definition;};
    struct StatsCache {uint64_t epoch=UINT64_MAX;std::vector<StatsPartState> inputs;std::vector<StatsPartContribution> contributions;std::vector<ReactorStatsSnapshot> reactor_snapshots;double x=0,y=0,theta=0,time=0,load=-1;Json stats=Json::object(),runtime=Json::object();};
    std::map<const Ship*,StatsCache> stats_cache_;
    struct ResourceDefinition {
        std::string category,circuit;
        bool retractable=false,solar=false,has_generator=false,fission=false,vulnerable=false,communication=false;
        double dry=0,hp=0,capacity_wh=0,idle=0,power=0,heat_fraction=1,metabolic=0;
        double search_range=0,tracking_range=0,communication_power=0;
        double normal_angle=0,panel_area=0,deployment=1,absorptivity=0,radiating_area=0,emissivity=0;
        double damage_temperature=500,critical_temperature=800;
    };
    std::unordered_map<const Json*,ResourceDefinition> resource_definitions_;
    uint64_t resource_definition_epoch_=UINT64_MAX;
    const ResourceDefinition& resource_definition(const Json&);
    struct IntegrationProfile {double control=0,orbit=0,resources=0,hazards=0;};
    IntegrationProfile integration_profile_;bool profile_integration_=false;
    const Json& mass_for(const Ship&,const std::vector<StatsPartState>* prepared_inputs=nullptr) const;
    Json initial_blueprint_=Json::object(),scene_=Json::object();double effective_warp_=1;
    void advance_with_budget(double simulation_dt,bool enforce_realtime_budget);
    Ship make_ship(const Json& blueprint,const State&,std::string origin="player");
    void update_resources(Ship&,double dt,const Json& thrust,const Json& rcs);
    void refresh_stats(Ship&,bool calculate_mass=true,StatsMutationScope* mutations=nullptr,const std::vector<StatsPartState>* prepared_inputs=nullptr);void integrate_ship(Ship&,double h,const Json* prepared_navigation=nullptr,const State* prepared_coast=nullptr);
    void refresh_orbital_roles();
    void separate_stage(Ship& parent,const Json& ring,bool radial);
    static void inherit_separated_command(const Ship& parent,Ship& child);
    void fleet();void collisions(const std::map<std::string,State>& before,double h);
    Json allocate_rcs(const Ship&,double torque,Vec2d force,std::map<std::string,double>* prepared_fuel=nullptr,double power_budget=1e100,double dt=0,const Json* reserved=nullptr,double maximum_nozzle_level=1) const;
    std::unordered_map<uint64_t,Json> debris_visual_sources_;
    uint64_t debris_visual_epoch_=0,next_debris_visual_source_=1;
    size_t debris_visual_created_=0,debris_visual_collected_=0;
    void reset_debris_visual_sources();
    void adopt_loaded_debris_visual_sources();
};
// Launch allegiance survives loss, reassignment or breakup of the firing hull.
std::string projectile_faction(const Simulation&,const Json&);

// Trusted, synchronous weapon writers opt in explicitly. The ordinary public
// refresh remains unrestricted, and any unknown writer invalidates its ship.
class StatsMutationScope {
public:
    explicit StatsMutationScope(Simulation&);~StatsMutationScope();
    StatsMutationScope(const StatsMutationScope&)=delete;StatsMutationScope& operator=(const StatsMutationScope&)=delete;
    static StatsMutationScope* current(const Simulation&);
    void mark_part(Ship&,size_t,StatsMutationKind);
    void mark_pose(Ship&);void invalidate(Ship&);void refresh(Ship&);
    void append_profile(Json&) const;
private:
    friend class Simulation;
    struct Entry {
        const Json::array_t* array=nullptr;const Json* data=nullptr;size_t size=0;uint64_t epoch=UINT64_MAX;
        std::string ship_id;bool ready=false,pose_dirty=false;
        std::vector<Simulation::StatsPartState> inputs;std::vector<uint8_t> dirty;std::vector<bool> reactors;
    };
    Simulation& simulation_;StatsMutationScope* previous_;bool active_=false,profile_=false;
    std::map<const Ship*,Entry> entries_;
    double inputs_ms_=0,mass_ms_=0,reactor_ms_=0,aggregate_ms_=0;
    size_t refresh_calls_=0,hint_hits_=0,full_fallbacks_=0,input_part_reads_=0,definition_reads_=0;
    static thread_local StatsMutationScope* current_;
};
}
