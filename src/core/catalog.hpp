#pragma once
#include "common.hpp"
#include <unordered_map>
namespace moonflight {
class ReadonlyDefinitionPin;
class Catalog {
public:
    Json parts=Json::object(),materials=Json::object(),fuels=Json::object(),engines=Json::object(),liquids=Json::object();
    Json presets=Json::array(),locales=Json::object(),weapons=Json::object(),surface=Json::object();
    void load(std::string directory);
    void load_documents(const Json& documents);
    const Json& definition(const Json& part) const;
    Json normalize_blueprint(const Json& input) const;
    Json mass_properties(const Json& parts) const;
    // Inertial-only consumers may skip extent/collision-radius construction.
    Json mass_properties(const Json& parts,bool include_extent) const;
    Json default_part(std::string type_id,std::string id,double x=0,double y=0) const;
    void sync_armor_shells(Json& parts,bool repair=false) const;
    Json cost_estimate(const Json& parts) const;
    std::vector<std::vector<Vec2d>> collision_polygons(const Json& part,bool armor=true) const;
    double separation(const Json& a,const Json& b,bool armor=true) const;
    Json connections(const Json& parts) const;
    Json connections_uncached(const Json& parts) const;
    Json connection_cache_statistics() const;
    Json normalization_profile() const;
    std::vector<Json> components(const Json& parts,const Json& edges=Json::array()) const;
    std::vector<Json> components_uncached(const Json& parts,const Json& edges=Json::array()) const;
    size_t connection_candidate_pairs() const;
    void begin_tick_cache() const;
    // Drawing may pin definitions only for stable, immutable part objects.
    // The caller must not mutate or relocate them before end_tick_cache().
    void prime_readonly_definitions(const Json& parts) const;
    void clear_readonly_definitions() const {readonly_definitions_.clear();}
    void end_tick_cache() const;
    uint64_t definition_epoch() const {return definition_epoch_;}
private:
    friend class ReadonlyDefinitionPin;
    std::vector<Json> components_calculate(const Json& parts,const Json& edges,bool memoize_connections) const;
    Json component_edges(const Json& parts,const Json& supplied,bool memoize_connections) const;
    std::vector<Json> components_from_edges(const Json& parts,const Json& effective_edges) const;
    struct FastDefinition {std::string id;double ammo,crew,crew_count,solar,radiator;const Json* value;std::string type;double width=-1,height=-1;std::string tank_material;bool tank_frame=false;std::string radiator_material,solar_material,panel_frame_material;bool crew_frame=false;double panel_root=-1;int rcs_count=1;};
    struct PersistentDefinition {std::vector<Json> fields;Json armor;const Json* value=nullptr;};
    mutable bool tick_cache_enabled_=false;
    mutable uint64_t definition_epoch_=0;
    mutable std::unordered_map<const Json*,FastDefinition> tick_definitions_;
    mutable std::unordered_map<const Json*,const Json*> readonly_definitions_;
    mutable std::unordered_map<const Json*,PersistentDefinition> persistent_definitions_;
    mutable std::unordered_map<std::string,Json> definition_cache_;
    mutable std::unordered_map<std::string,std::vector<std::vector<Vec2d>>> polygon_cache_;
};
// Pin one immutable drawing object without clearing a caller's other pins.
// The caller must not mutate or relocate the object during this scope.
class ReadonlyDefinitionPin {
public:
    ReadonlyDefinitionPin(const Catalog&,const Json&);
    ~ReadonlyDefinitionPin();
    ReadonlyDefinitionPin(const ReadonlyDefinitionPin&)=delete;
    ReadonlyDefinitionPin& operator=(const ReadonlyDefinitionPin&)=delete;
private:
    const Catalog* catalog_=nullptr;
    const Json* part_=nullptr;
    const Json* previous_=nullptr;
    uint64_t epoch_=0;
};
}
