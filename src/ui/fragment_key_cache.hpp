#pragma once
#include "core/common.hpp"
#include <cstddef>
#include <cstdint>
#include <string>

namespace godot {
// Owned by one immutable, full-source-validated drawing template. Only the
// clip, surface-only mode, cosmetic seed, heat and opacity may change here.
// Heat/opacity are not part of the original part_mesh_key at all.
struct FragmentMeshKeyCache {
    const moonflight::Json* definition=nullptr;
    double scale=0;
    bool ready=false;
    std::string before_clip,after_clip;
    uint64_t builds=0,hits=0;
    static constexpr std::size_t max_static_bytes=128*1024;
};

// A trusted draw scope, rather than an authored JSON flag, activates reuse.
// Recursive draws restore their caller's exact context on every exit.
class FragmentMeshKeyScope {
public:
    FragmentMeshKeyScope(const moonflight::Json& part,FragmentMeshKeyCache& cache)
        :part_(&part),cache_(&cache),previous_(active_){active_=this;}
    ~FragmentMeshKeyScope(){active_=previous_;}
    FragmentMeshKeyScope(const FragmentMeshKeyScope&)=delete;
    FragmentMeshKeyScope& operator=(const FragmentMeshKeyScope&)=delete;
    static FragmentMeshKeyCache* for_part(const moonflight::Json& part){
        return active_&&active_->part_==&part?active_->cache_:nullptr;
    }
private:
    const moonflight::Json* part_;
    FragmentMeshKeyCache* cache_;
    FragmentMeshKeyScope* previous_;
    inline static thread_local FragmentMeshKeyScope* active_=nullptr;
};
}
