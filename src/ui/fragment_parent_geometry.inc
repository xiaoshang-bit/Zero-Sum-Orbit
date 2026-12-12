// Immutable source-space artwork shared by siblings. Every fragment retains
// its original clip, UV reconstruction, ordered surface layers and live heat.
struct FragmentParentGeometry {
    Json source,configuration;
    PartMesh fittings,body,armor,marks,cut_fittings,cut_body,cut_armor,full_marks;
    size_t fittings_peak=0,bytes=0;uint64_t used=0;
};
std::map<std::string,std::shared_ptr<FragmentParentGeometry>> fragment_parent_geometry;
constexpr size_t fragment_parent_geometry_budget=256*1024*1024,fragment_parent_geometry_limit=1024;
size_t fragment_parent_geometry_bytes=0,fragment_parent_geometry_peak=0;
uint64_t fragment_parent_geometry_serial=0,fragment_parent_geometry_builds=0,fragment_parent_geometry_hits=0,fragment_parent_geometry_evictions=0,fragment_parent_geometry_verified=0;
bool fragment_parent_live_field(const std::string& key){return key=="cppFragmentClip"||key=="temperatureK"||key=="cppFragmentOpacity"||key=="cppFragmentVariationSeed";}
bool fragment_parent_source_equal(const Json& source,const Json& frozen){
    size_t fields=0;for(const auto& item:source.items()){if(fragment_parent_live_field(item.key()))continue;++fields;auto previous=frozen.find(item.key());if(previous==frozen.end()||*previous!=item.value())return false;}
    return fields==frozen.size();
}
void verify_fragment_parent_mesh(const PartMesh& actual,const PartMesh& cached){
    if(actual.rejected!=cached.rejected||actual.vertex_limit!=cached.vertex_limit||actual.vertices.size()!=cached.vertices.size()||actual.colors.size()!=cached.colors.size()||
       (!actual.vertices.empty()&&std::memcmp(actual.vertices.data(),cached.vertices.data(),actual.vertices.size()*sizeof(Vector3)))||
       (!actual.colors.empty()&&std::memcmp(actual.colors.data(),cached.colors.data(),actual.colors.size()*sizeof(Color))))
        throw std::runtime_error("Fragment parent artwork differs from uncached geometry");
    ++fragment_parent_geometry_verified;
}
void clear_fragment_parent_geometry(){
    fragment_parent_geometry.clear();fragment_parent_geometry_bytes=fragment_parent_geometry_peak=0;
    fragment_parent_geometry_serial=fragment_parent_geometry_builds=fragment_parent_geometry_hits=fragment_parent_geometry_evictions=fragment_parent_geometry_verified=0;
}
void store_fragment_parent_geometry(const std::string& key,const std::shared_ptr<FragmentParentGeometry>& entry){
    entry->bytes=(key.size()+entry->source.dump().size()+entry->configuration.dump().size())*16+4096;
    for(const auto* mesh:{&entry->fittings,&entry->body,&entry->armor,&entry->marks,&entry->cut_fittings,&entry->cut_body,&entry->cut_armor,&entry->full_marks})
        entry->bytes+=mesh->vertices.capacity()*sizeof(Vector3)+mesh->colors.capacity()*sizeof(Color);
    if(entry->bytes>fragment_parent_geometry_budget)return;
    auto existing=fragment_parent_geometry.find(key);if(existing!=fragment_parent_geometry.end()){fragment_parent_geometry_bytes-=existing->second->bytes;fragment_parent_geometry.erase(existing);}
    while(!fragment_parent_geometry.empty()&&(fragment_parent_geometry.size()>=fragment_parent_geometry_limit||entry->bytes>fragment_parent_geometry_budget-fragment_parent_geometry_bytes)){
        auto old=std::min_element(fragment_parent_geometry.begin(),fragment_parent_geometry.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});
        fragment_parent_geometry_bytes-=old->second->bytes;fragment_parent_geometry.erase(old);++fragment_parent_geometry_evictions;
    }
    fragment_parent_geometry_bytes+=entry->bytes;fragment_parent_geometry_peak=std::max(fragment_parent_geometry_peak,fragment_parent_geometry_bytes);
    entry->used=++fragment_parent_geometry_serial;fragment_parent_geometry.emplace(key,entry);
}
