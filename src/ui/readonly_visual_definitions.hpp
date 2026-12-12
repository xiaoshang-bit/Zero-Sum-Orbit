#pragma once
#include "core/catalog.hpp"
#include <cstdint>

namespace moonflight {
// Prepared at the start of an immutable blueprint draw. Catalog owns the
// values in an unordered_map: rehash preserves references; every clear first
// increments definition_epoch(). This cache never changes Catalog's lifetime.
class ReadonlyVisualDefinitions {
    const Catalog* catalog_=nullptr;
    uint64_t epoch_=0;
    Json snapshot_;
    const Json* begin_=nullptr;
    std::vector<const Json*> values_;
    struct Moment{double mass=0;Vec2d weighted;};
    std::vector<Moment> moments_;
    Vec2d center_;
    uint64_t revision_=0;
    bool revision_exhausted_=false;
    const Json* immutable_source_=nullptr;
public:
    void prepare(const Catalog& c,const Json& parts){
        // A bare prepare never certifies a later draw. The scoped factory
        // below establishes the proof only after this full comparison succeeds.
        immutable_source_=nullptr;
        const auto& array=parts.get_ref<const Json::array_t&>();const Json* begin=array.empty()?nullptr:array.data();
        const bool compatible=catalog_==&c&&epoch_==c.definition_epoch()&&snapshot_.is_array()&&snapshot_.size()==parts.size()&&values_.size()==parts.size()&&moments_.size()==parts.size();
        if(compatible&&snapshot_==parts){begin_=begin;return;}
        if(!compatible){snapshot_=parts;values_.resize(parts.size());moments_.resize(parts.size());}
        double mass=0;Vec2d moment;
        for(size_t i=0;i<parts.size();++i){const auto& p=parts[i];if(!compatible||snapshot_[i]!=p){
            const auto& d=c.definition(p);values_[i]=&d;Moment item;
            if(!flag(p,"destroyed")&&flag(p,"attached",true)){item.mass=number(d,"dryMassKg")+number(p,"fuelKg");auto offset=rotate({item.mass>0?number(d,"armorFirstMomentXKgM")/item.mass:0,number(d,"massCenterOffsetY",number(d,"centerOffsetY"))*(flag(p,"mirrored")?-1:1)},number(p,"angle"));item.weighted=(Vec2d{number(p,"x"),number(p,"y")}+offset)*item.mass;}
            moments_[i]=item;if(compatible)snapshot_[i]=p;
            }
            // Sum in the original part order: editing a pose changes only that
            // part's first moment, without an incremental floating-point drift.
            mass+=moments_[i].mass;moment=moment+moments_[i].weighted;
        }
        center_=mass>0?moment/mass:Vec2d{};catalog_=&c;epoch_=c.definition_epoch();begin_=begin;
        if(!revision_exhausted_){if(++revision_==0)revision_exhausted_=true;}
    }
    class ImmutableDrawProof {
        ReadonlyVisualDefinitions* owner_;
    public:
        ImmutableDrawProof(ReadonlyVisualDefinitions& owner,const Catalog& c,const Json& parts):owner_(&owner){owner.prepare(c,parts);owner.immutable_source_=&parts;}
        ImmutableDrawProof(const ImmutableDrawProof&)=delete;
        ImmutableDrawProof& operator=(const ImmutableDrawProof&)=delete;
        ~ImmutableDrawProof(){owner_->immutable_source_=nullptr;}
    };
    // The caller must not mutate parts inside this synchronous draw scope.
    // Outside the scope the token is zero, even when the storage address and
    // length happen to match a previously prepared blueprint.
    ImmutableDrawProof prepare_immutable_draw(const Catalog& c,const Json& parts){return ImmutableDrawProof(*this,c,parts);}
    uint64_t prepared_revision(const Catalog& c,const Json& parts)const{
        if(revision_exhausted_||immutable_source_!=&parts||catalog_!=&c||epoch_!=c.definition_epoch()||!parts.is_array()||parts.size()!=values_.size())return 0;
        const auto& array=parts.get_ref<const Json::array_t&>();
        return (array.empty()?nullptr:array.data())==begin_?revision_:0;
    }
    const Json& get(const Catalog& c,const Json& part)const{
        if(catalog_==&c&&epoch_==c.definition_epoch()&&begin_){auto address=reinterpret_cast<std::uintptr_t>(&part),base=reinterpret_cast<std::uintptr_t>(begin_);if(address>=base&&address-base<values_.size()*sizeof(Json)&&(address-base)%sizeof(Json)==0)return *values_[(address-base)/sizeof(Json)];}
        return c.definition(part);
    }
    Vec2d center_of_mass()const{return center_;}
};
inline ReadonlyVisualDefinitions& readonly_visual_definitions(){static ReadonlyVisualDefinitions cache;return cache;}
inline const Json& readonly_visual_definition(const Catalog& c,const Json& part){return readonly_visual_definitions().get(c,part);}
}
