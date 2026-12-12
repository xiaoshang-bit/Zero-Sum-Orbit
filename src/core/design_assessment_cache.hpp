#pragma once
#include "catalog.hpp"
#include <array>
#include <map>

namespace moonflight {
// Conservative accounting includes tree nodes, strings and container slack.
// A too-large input is assessed normally without retaining a cache entry.
inline size_t design_json_bytes(const Json& value,size_t limit){
    size_t bytes=sizeof(Json)+96;auto add=[&](size_t amount){bytes=amount>limit||bytes>limit-amount?limit+1:bytes+amount;};
    if(value.is_string())add(value.get_ref<const std::string&>().capacity()+1);
    else if(value.is_array()){add(value.get_ref<const Json::array_t&>().capacity()*sizeof(Json));for(const auto& item:value){add(design_json_bytes(item,limit));if(bytes>limit)break;}}
    else if(value.is_object())for(const auto& item:value.items()){add(item.key().capacity()+1+96);add(design_json_bytes(item.value(),limit));if(bytes>limit)break;}
    return bytes;
}
class DesignAssessmentCache {
    struct Entry{Json parts,value;size_t bytes=0;uint64_t used=0;};
    const Catalog* catalog_=nullptr;uint64_t epoch_=0,serial_=0,hits_=0,misses_=0,clears_=0;
    std::array<Json,7> sources_;std::map<std::string,Entry> entries_;size_t bytes_=0,source_bytes_=0;bool enabled_=false;Json scratch_;
public:
    static constexpr size_t budget_bytes=32*1024*1024,entry_limit=4096;
    uint64_t generation()const{return clears_;}
    static bool same_body(const Json& neutral,const Json& body){
        if(!neutral.is_array()||!body.is_array()||neutral.size()!=body.size())return false;
        for(size_t i=0;i<body.size();++i){size_t fields=0;for(const auto& field:body[i].items()){if(field.key()=="x"||field.key()=="y")continue;++fields;auto previous=neutral[i].find(field.key());if(previous==neutral[i].end()||*previous!=field.value())return false;}if(fields!=neutral[i].size())return false;}return true;
    }
    static Json neutral_body(const Json& body){Json neutral=body;for(auto& part:neutral){part.erase("x");part.erase("y");}return neutral;}
    void prepare(const Catalog& c){
        const std::array<const Json*,7> current={&c.parts,&c.materials,&c.fuels,&c.engines,&c.liquids,&c.weapons,&c.surface};
        bool same=catalog_==&c&&epoch_==c.definition_epoch();for(size_t i=0;same&&i<current.size();++i)same=sources_[i]==*current[i];if(same)return;
        entries_.clear();bytes_=source_bytes_=0;++clears_;enabled_=true;
        for(size_t i=0;i<current.size();++i){const auto estimate=design_json_bytes(*current[i],budget_bytes);if(estimate>budget_bytes-source_bytes_){enabled_=false;break;}source_bytes_+=estimate;}
        for(size_t i=0;i<current.size();++i)sources_[i]=enabled_?*current[i]:Json();
        if(!enabled_)source_bytes_=0;bytes_=source_bytes_;catalog_=&c;epoch_=c.definition_epoch();
    }
    template<class F>const Json& get(const std::string& kind,const Json& body,F assess){
        if(!enabled_){++misses_;scratch_=assess();return scratch_;}
        // Translation changes attachment groups, which the caller recomputes,
        // but not an already-grouped body's load, staffing or thrust magnitude.
        const auto key=kind+"|"+(body.empty()?std::string():text(body.front(),"id"));auto found=entries_.find(key);
        if(found!=entries_.end()&&same_body(found->second.parts,body)){++hits_;found->second.used=++serial_;return found->second.value;}
        Json neutral=neutral_body(body);
        ++misses_;Json value=assess();size_t size=design_json_bytes(neutral,budget_bytes);auto value_bytes=design_json_bytes(value,budget_bytes);size=size>budget_bytes||value_bytes>budget_bytes-size?budget_bytes+1:size+value_bytes;
        if(size>budget_bytes||key.capacity()+256>budget_bytes-size||size+key.capacity()+256>budget_bytes-source_bytes_){scratch_=std::move(value);return scratch_;}size+=key.capacity()+256;
        if(found!=entries_.end()){bytes_-=found->second.bytes;entries_.erase(found);}
        while(!entries_.empty()&&(entries_.size()>=entry_limit||bytes_+size>budget_bytes)){auto oldest=std::min_element(entries_.begin(),entries_.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});bytes_-=oldest->second.bytes;entries_.erase(oldest);}
        bytes_+=size;return entries_.emplace(key,Entry{std::move(neutral),std::move(value),size,++serial_}).first->second.value;
    }
    Json statistics()const{return {{"entries",entries_.size()},{"reservedBytes",bytes_},{"budgetBytes",budget_bytes},{"hits",hits_},{"misses",misses_},{"clears",clears_},{"enabled",enabled_}};}
};
}
