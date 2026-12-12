#pragma once
#include "common.hpp"
#include <limits>
#include <unordered_map>

namespace moonflight::projectile_contact_detail {
struct LocalBounds {
    double min_x=INFINITY,min_y=INFINITY,max_x=-INFINITY,max_y=-INFINITY;
    bool contains(Vec2d point,double padding) const {
        return point.x>=min_x-padding&&point.x<=max_x+padding&&point.y>=min_y-padding&&point.y<=max_y+padding;
    }
};

// Borrowed only during a synchronous internal geometry phase. IDs/array
// membership are fixed until invalidate(owner); geometry writers must call
// invalidate_part(part) or invalidate(owner). Never retain across callbacks,
// public unrestricted editing, refit/restore, or simulation steps.
// Continuation lookup intentionally includes dead/detached records, unlike the
// ordinary alive-only ray hull list. Stored indices survive vector relocation.
class PartBoundsCache {
    struct Binding {size_t first=0;bool duplicate=false;};
    struct Bound {LocalBounds value;bool destroyed=false,attached=true;};
    struct Entry {
        const Json::array_t* array=nullptr;const Json* base=nullptr;size_t size=0;uint64_t epoch=0;
        std::unordered_map<std::string,Binding> ids;
        std::unordered_map<size_t,Bound> bounds;
    };
    std::unordered_map<const void*,Entry> owners_;
public:
    template<class Build>
    bool contains(const void* owner,const Json& parts,uint64_t epoch,const std::string& id,
                  Vec2d point,double padding,Build&& build){
        const auto& array=parts.get_ref<const Json::array_t&>();
        auto& entry=owners_[owner];const Json* base=array.empty()?nullptr:array.data();
        if(entry.array!=&array||entry.base!=base||entry.size!=array.size()||entry.epoch!=epoch){
            entry=Entry{};entry.array=&array;entry.base=base;entry.size=array.size();entry.epoch=epoch;
        }
        auto found=entry.ids.find(id);
        if(found==entry.ids.end()){
            // Bind requested IDs without allocating entries for the hull.
            // array.size() also memoizes a miss until membership changes.
            Binding binding{array.size(),false};
            for(size_t index=0;index<array.size();++index)if(text(array[index],"id")==id){
                if(binding.first==array.size())binding.first=index;
                else{binding.duplicate=true;break;}
            }
            found=entry.ids.emplace(id,binding).first;
        }
        if(found->second.first==array.size())return false;
        auto inside=[&](size_t index){
            const auto& part=array[index];const bool destroyed=flag(part,"destroyed"),attached=flag(part,"attached",true);
            auto bound=entry.bounds.find(index);
            if(bound==entry.bounds.end()||bound->second.destroyed!=destroyed||bound->second.attached!=attached){
                Bound fresh{build(part,index),destroyed,attached};
                if(bound==entry.bounds.end())bound=entry.bounds.emplace(index,std::move(fresh)).first;
                else bound->second=std::move(fresh);
            }
            return bound->second.value.contains(point,padding);
        };
        if(!found->second.duplicate)return inside(found->second.first);
        // Valid flight saves have unique IDs. Preserve the unrestricted old
        // loop for duplicate raw inputs: first matching ID whose box contains
        // the point wins, rather than stopping at the first matching ID alone.
        for(size_t index=found->second.first;index<array.size();++index)
            if(text(array[index],"id")==id&&inside(index))return true;
        return false;
    }
    void invalidate(const void* owner){owners_.erase(owner);}
    void clear(){owners_.clear();}
    void invalidate_part(const Json& part){
        const auto pointer=reinterpret_cast<uintptr_t>(&part);
        for(auto& owner:owners_){auto& entry=owner.second;if(!entry.base)continue;
            const auto base=reinterpret_cast<uintptr_t>(entry.base);if(pointer<base)continue;
            const auto offset=pointer-base;if(offset%sizeof(Json))continue;const auto index=offset/sizeof(Json);
            if(index<entry.size)entry.bounds.erase(size_t(index));
        }
    }
};
}
