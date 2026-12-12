#pragma once
#include "core/design_assessment_cache.hpp"
#include "core/blueprint_warnings.hpp"
#include "core/simulation.hpp"
namespace moonflight {
inline DesignAssessmentCache& assembly_assessments(){static DesignAssessmentCache cache;return cache;}
inline const Json& assembly_body_assessment(const Catalog& c,const Json& parts){return assembly_assessments().get("warnings",parts,[&]{return blueprint_body_warnings(c,parts,0);});}
class AssemblyWarningReportCache {
    std::vector<Json> groups_;Json report_;uint64_t generation_=0,serial_=0;size_t bytes_=0;bool empty_=false,valid_=false;
public:
    static constexpr size_t budget_bytes=32*1024*1024;
    uint64_t serial()const{return serial_;}
    const Json& get(const Catalog& c,const Json& blueprint,const std::vector<Json>& groups){
        assembly_assessments().prepare(c);const bool empty=!blueprint.contains("parts")||!blueprint["parts"].is_array()||blueprint["parts"].empty();
        bool same=valid_&&generation_==assembly_assessments().generation()&&empty_==empty&&groups_.size()==groups.size();for(size_t i=0;same&&i<groups.size();++i)same=DesignAssessmentCache::same_body(groups_[i],groups[i]);if(same)return report_;
        Json issues=Json::array(),bodies=Json::array();
        if(empty)report_=blueprint_warnings_from_groups(c,blueprint,groups);
        else{for(size_t index=0;index<groups.size();++index){const auto& assessed=assembly_body_assessment(c,groups[index]);for(auto issue:assessed["issues"]){issue["bodyIndex"]=int(index);issues.push_back(std::move(issue));}auto body=assessed["body"];body["bodyIndex"]=int(index);bodies.push_back(std::move(body));}const bool has_issues=!issues.empty();report_={{"issues",std::move(issues)},{"bodies",std::move(bodies)},{"hasIssues",has_issues},{"basis","initial-design-installed-nozzle-envelope"}};}
        ++serial_;generation_=assembly_assessments().generation();empty_=empty;groups_.clear();bytes_=design_json_bytes(report_,budget_bytes);valid_=bytes_<=budget_bytes;
        for(const auto& group:groups){auto neutral=DesignAssessmentCache::neutral_body(group);auto amount=design_json_bytes(neutral,budget_bytes);if(!valid_||amount>budget_bytes-bytes_){valid_=false;break;}bytes_+=amount;groups_.push_back(std::move(neutral));}
        if(!valid_){groups_.clear();bytes_=0;}return report_;
    }
    Json statistics()const{return {{"reservedBytes",bytes_},{"budgetBytes",budget_bytes},{"retained",valid_},{"serial",serial_}};}
};
inline AssemblyWarningReportCache& assembly_warning_cache(){static AssemblyWarningReportCache cache;return cache;}
inline const Json& assembly_warning_report(const Catalog& c,const Json& blueprint,const std::vector<Json>& groups){return assembly_warning_cache().get(c,blueprint,groups);}
inline const Json& assembly_body_propulsion(const Catalog& c,const Json& parts){
    return assembly_assessments().get("propulsion",parts,[&]{
        bool engine=false;for(const auto& p:parts)if(!flag(p,"destroyed")&&flag(p,"attached",true)&&flag(p,"enabled",true)&&!flag(p,"electronicsFailed")&&text(c.definition(p),"category")=="engine"){engine=true;break;}
        if(!engine)return Json{{"thrustN",0.},{"netThrustN",0.},{"deltaVMS",0.}};
        Simulation assessment(const_cast<Catalog*>(&c));Ship body;body.parts=parts;const auto drive=assessment.drive(body);return Json{{"thrustN",number(drive,"thrustN")},{"netThrustN",number(drive,"netThrustN")},{"deltaVMS",assessment.remaining_dv(body)}};
    });
}
}
