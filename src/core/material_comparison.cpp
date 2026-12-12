#include "material_comparison.hpp"
#include <cctype>
namespace moonflight {
namespace {
struct Model {double low,high;bool equivalent;const char* basis;};
bool finite_number(const Json& j){return j.is_number()&&std::isfinite(j.get<double>());}
bool has(const std::string& s,const char* part){return s.find(part)!=std::string::npos;}
std::string classification(const Json& source){auto name=text(source,"name"),id=text(source,"id"),family=text(source,"family");for(auto& ch:name)if(static_cast<unsigned char>(ch)<128)ch=char(std::tolower(static_cast<unsigned char>(ch)));
    if(has(name,"mxene")||has(name,"纳米管")||has(name,"石墨烯"))return "纳米材料/组装体";
    if(has(name,"气凝胶"))return "多孔气凝胶";
    if(has(name,"氧化铝")||has(name,"al2o3")||has(name,"al₂o₃")||has(name,"石英")||has(name,"碳化硼")||family=="ceramic")return "陶瓷/玻璃";
    if(has(name,"ti₃al")||has(name,"tial")||has(name,"ti3al"))return "脆性金属间化合物";
    if(has(name,"pica")||has(name,"avcoat")||has(name,"酚醛"))return "烧蚀复合材料";
    if(has(name,"cfrp")||has(name,"碳纤维")||has(name,"碳/碳")||has(name,"c/c")||has(name,"c/sic")||has(name,"sic/sic")||has(name,"b/al")||has(name,"sic/al")||has(name,"sic/ti")||has(name,"石墨"))return "复合材料/碳材";
    if(family=="wood")return "木材/芯材";if(family=="polymer")return "聚合物";
    if(family=="composite"&&(id=="M-13"||id=="MAT-015"||id=="MAT-016"||id=="MAT-017"||id=="MAT-020"||id=="MAT-021"||id=="MAT-066"||id=="MAT-067"))return "金属";
    if(family=="composite")return "复合材料/碳材";return "金属";
}
const std::map<std::string,Model>& strengths(){static const std::map<std::string,Model> table={
    {"MAT-014",{700,950,false,"单晶镍基合金室温代表范围；晶向与热处理未确定，不由单一抗拉值反推实测屈服"}},
    {"MAT-015",{150,450,true,"纯钨室温脆性、加工及再结晶状态未知；仅作游戏等效起始失效阈值"}},
    {"MAT-016",{200,450,false,"退火/加工态纯钼的宽范围保守比较模型"}},{"MAT-017",{100,250,false,"退火纯钽产品状态未指定，采用保守宽范围"}},
    {"MAT-018",{80,240,false,"纯铌状态未指定的保守屈服比较范围"}},{"MAT-020",{500,650,false,"TZM钼合金选取低于现有700MPa游戏抗拉值的屈服范围"}},
    {"MAT-025",{1500,1850,false,"300M结构热处理状态；用现有1862–2068MPa抗拉审核范围约束屈服估值"}},
    {"MAT-028",{150,350,false,"磷青铜软硬态未定；不把高冷作强度当全族典型"}},{"MAT-029",{100,250,false,"CuNi成分与加工态未定的保守范围"}},
    {"MAT-031",{200,500,true,"NiTi采用相变平台/初始失效的游戏等效范围，不等同常规0.2%塑性屈服"}},
    {"MAT-032",{90,160,false,"AZ91铸造状态未定，采用宽范围"}},{"MAT-033",{110,180,false,"AZ91E-T6铸件保守估值，仍需批次/铸造缺陷数据"}},
    {"MAT-036",{350,550,true,"Ti3Al脆性金属间化合物的游戏等效失效范围"}},{"MAT-037",{200,350,true,"TiAl晶向/工艺未定，采用脆性等效失效而非通用塑性屈服"}},{"MAT-038",{50,100,true,"TiAl3相的脆性等效失效阈值，不声称存在可测宏观塑性屈服"}},
    {"MAT-040",{300,450,true,"30%SiCp/Al基体未指定，按金属基复材起始失效作游戏等效"}},{"MAT-041",{150,350,true,"B/Al纵向1400MPa不能替代板材屈服；按铝基体/界面控制的保守等效范围"}},{"MAT-042",{450,750,true,"SiC/Ti按基体与界面起始失效作等效，不复制纤维轴向抗拉"}},
    {"MAT-043",{80,180,true,"C/SiC无通用塑性屈服；按脆性/界面起始失效作游戏等效"}},{"MAT-044",{50,110,true,"SiC/SiC的纤维、界面与孔隙未定，按低于游戏抗拉的起始损伤等效"}},{"MAT-045",{60,140,true,"C/C编织与取向未知，按起始损伤等效"}},
    {"MAT-046",{90,300,true,"T800H裸纤维5490MPa不用于板材；厂家横向/轴向复材差异很大，采用保守无铺层游戏等效范围"}},
    {"MAT-047",{40,120,true,"PAN碳/酚醛按界面和基体起始损伤等效"}},{"MAT-048",{20,60,true,"粘胶基碳/酚醛按界面和基体起始损伤等效"}},
    {"MAT-049",{.5,3,true,"轻质多孔PICA不使用旧150MPa占位抗拉值推算；此为可压溃/损伤的低强度游戏阈值"}},{"MAT-050",{3,12,true,"Avcoat多孔烧蚀体采用游戏等效损伤阈值，不使用旧150MPa占位值推算"}},
    {"MAT-051",{20,50,true,"各向同性石墨按脆性起裂等效"}},{"MAT-052",{40,100,true,"高强石墨牌号未知，按保守脆性起裂等效"}},
    {"MAT-053",{100,250,true,"B4C陶瓷无金属式屈服，按缺陷控制的游戏等效起裂范围"}},{"MAT-054",{120,280,true,"SiC陶瓷按脆性起裂等效，未冒充压缩强度或塑性屈服"}},{"MAT-055",{180,400,true,"Si3N4陶瓷按脆性起裂等效"}},{"MAT-056",{80,200,true,"Al2O3应归陶瓷；按脆性起裂等效，不按原aluminum分组套金属公式"}},{"MAT-057",{15,40,true,"熔融石英表面缺陷敏感，无常规拉伸塑性屈服，取脆性等效阈值"}},
    {"MAT-058",{55,85,true,"DuPont HN室温3%屈服点69MPa作为参照；代表取约70，不冒充0.2%屈服或所有膜厚实测值"}},
    {"MAT-059",{.05,.5,true,"SiO2气凝胶为多孔弱结构，不由旧150MPa占位抗拉推导"}},{"MAT-060",{.05,.4,true,"碳气凝胶孔隙/密度未定，取多孔结构等效阈值"}},{"MAT-061",{.1,1,true,"SiC气凝胶不按致密SiC强度换算，取多孔结构等效阈值"}},
    {"MAT-062",{80,180,false,"退火纯铁代表范围；不从原500MPa占位抗拉值反推"}},{"MAT-063",{15,45,false,"退火/软态纯铝范围；不把原500MPa占位抗拉当纯铝实测"}},{"MAT-065",{35,100,false,"退火纯铜代表范围，加工硬化未确定"}},{"MAT-066",{20,70,false,"软态纯金代表范围"}},{"MAT-067",{35,100,false,"软态纯银代表范围"}},{"MAT-068",{150,300,false,"工业纯钛低至中等级的保守比较范围，牌号仍未指定"}},{"MAT-069",{80,200,false,"退火纯镍代表范围；不从原500MPa占位抗拉值反推"}},
    {"MAT-070",{1,2,true,"白松横纹抗拉口径保持，按起裂等效；不换成高得多的顺纹强度"}},{"MAT-071",{2.5,5,true,"白橡横纹抗拉口径保持，按起裂等效"}},{"MAT-072",{.5,2,true,"轻木芯材按压溃/剪切起始损伤的游戏等效，不当实体顺纹屈服"}},
    {"MAT-080",{8,16,true,"PTFE黏弹性、应变速率未定，取约定变形阈值作游戏等效"}},{"MAT-083",{35,60,true,"PMMA脆性断裂前的游戏等效失效，不当金属式塑性屈服"}},
    {"MAT-084",{200,600,true,"单根MWCNT的11–63GPa不是宏观板材；仅取游戏组装构件等效阈值"}},{"MAT-085",{250,650,true,"研究级CNT纤维强度不能迁移为无方向装甲板；取游戏等效阈值"}},{"MAT-086",{250,750,true,"单层石墨烯纳米压痕指标不能迁移为板材屈服；取游戏等效阈值"}},{"MAT-087",{200,600,true,"研究级石墨烯纤维取游戏组装构件等效值，不移用纤维轴向强度"}},
    {"MAT-088",{80,250,true,"单层MXene试样不可比宏观金属板；端基、缺陷与组装界面按游戏等效处理"}},{"MAT-089",{15,35,true,"MXene组装膜以现有36–61MPa抗拉审核范围约束等效起始失效"}}
};return table;}
const std::map<std::string,std::pair<double,double>>& temperatures(){static const std::map<std::string,std::pair<double,double>> table={
    {"MAT-008",{300,500}},{"MAT-020",{1000,1400}},{"MAT-021",{1200,1600}},{"MAT-022",{300,600}},{"MAT-023",{300,600}},{"MAT-024",{500,750}},{"MAT-025",{300,500}},{"MAT-026",{300,500}},
    {"MAT-028",{150,350}},{"MAT-029",{250,450}},{"MAT-032",{100,200}},{"MAT-033",{120,220}},{"MAT-034",{150,250}},{"MAT-036",{600,800}},{"MAT-037",{700,900}},
    {"MAT-040",{300,500}},{"MAT-041",{250,450}},{"MAT-042",{500,800}},{"MAT-043",{900,1200}},{"MAT-044",{1200,1600}},{"MAT-045",{1600,2200}},{"MAT-046",{150,350}},
    {"MAT-047",{300,650}},{"MAT-048",{280,600}},{"MAT-049",{300,650}},{"MAT-050",{280,600}},{"MAT-051",{1600,2200}},{"MAT-052",{1600,2300}},{"MAT-053",{1500,2000}},
    {"MAT-057",{950,1300}},{"MAT-058",{250,400}},{"MAT-059",{500,900}},{"MAT-060",{800,1400}},{"MAT-061",{900,1400}},
    {"MAT-070",{180,300}},{"MAT-071",{180,300}},{"MAT-072",{160,280}},{"MAT-073",{80,120}},
    {"MAT-084",{300,600}},{"MAT-085",{250,500}},{"MAT-086",{300,600}},{"MAT-087",{250,500}},{"MAT-088",{150,350}},{"MAT-089",{120,300}},{"MAT-090",{600,900}}
};return table;}
double representative(double low,double high){double value=(low+high)/2,quantum=value>=100?5:value>=10?1:value>=1?.1:.01;return std::clamp(std::round(value/quantum)*quantum,low,high);}
Model strength_model(const Json& source,const std::string& cls){auto found=strengths().find(text(source,"id"));if(found!=strengths().end())return found->second;
    double tensile=number(source,"tensileMPa",100);if(!std::isfinite(tensile)||tensile<=0)tensile=100;
    if(cls=="陶瓷/玻璃"||cls=="脆性金属间化合物")return {tensile*.25,tensile*.6,true,"脆性材料按现有游戏抗拉值25%–60%作起始失效等效；不是塑性屈服"};
    if(cls=="多孔气凝胶")return {.05,.5,true,"孔隙和密度未知的多孔弱结构游戏等效，不使用致密相强度"};
    if(cls=="纳米材料/组装体")return {50,250,true,"尺寸、组装及界面未知，使用保守游戏构件等效；不移用单原子层/单纤维GPa级强度"};
    if(cls=="复合材料/碳材"||cls=="烧蚀复合材料"||cls=="木材/芯材")return {tensile*.25,tensile*.55,true,"使用现有宏观游戏抗拉值25%–55%的起始损伤等效，铺层/孔隙/取向未指定"};
    if(cls=="聚合物")return {tensile*.4,tensile*.7,true,"以既有抗拉值40%–70%估算约定变形阈值，黏弹性和应变率未求解"};
    return {tensile*.55,tensile*.8,false,"金属状态不完整，按已有游戏抗拉值55%–80%取宽范围屈服比较估值"};
}
std::pair<double,double> thermal_model(const Json& source,const std::string& cls){auto found=temperatures().find(text(source,"id"));if(found!=temperatures().end())return found->second;
    auto name=text(source,"name"),family=text(source,"family");if(has(name,"CFRP")||has(name,"cfrp"))return {120,180};if(has(name,"SIGRABOND")||has(name,"碳/碳"))return {1400,2000};
    if(cls=="陶瓷/玻璃")return {900,1400};if(cls=="多孔气凝胶")return {500,1000};if(cls=="纳米材料/组装体")return {150,400};if(cls=="木材/芯材")return {180,300};if(cls=="聚合物")return {100,180};if(cls=="烧蚀复合材料")return {280,650};if(cls=="复合材料/碳材")return {250,600};
    if(family=="aluminum")return {200,400};if(family=="magnesium")return {100,200};if(family=="titanium")return {350,600};if(family=="nickel")return {700,1000};if(family=="copper")return {150,350};if(family=="niobium")return {1000,1400};return {300,600};
}
Json evidence(const Json& source){Json urls=Json::array();if(source.contains("audit")&&source["audit"].is_object()&&source["audit"].contains("urls")&&source["audit"]["urls"].is_array())urls=source["audit"]["urls"];return urls;}
}
Json material_comparison_record(const Json& source){
    if(!source.is_object())return source;Json out=source;auto cls=classification(source);out["_comparisonClass"]=cls;
    Json estimates=source.value("_comparisonEstimates",Json::object());if(!estimates.is_object())estimates=Json::object();
    const Json originalAudit=source.value("audit",Json(nullptr));Json audit=originalAudit.is_object()?originalAudit:Json::object();
    const std::string context="仅供游戏材料比较；室温、准静态、未指定制品/方向的代表模型，非实测、设计许用值或装甲物理输入。";
    if(!source.contains("yieldMPa")||!finite_number(source["yieldMPa"])){
        auto model=strength_model(source,cls);double value=representative(model.low,model.high);out["yieldMPa"]=value;
        estimates["yieldMPa"]={{"method",model.equivalent?"游戏等效失效阈值估算":"分材料/状态的保守屈服范围估算"},{"basis",model.basis},{"context",context},{"range",Json::array({model.low,model.high})},{"unit","MPa"},{"equivalent",model.equivalent},{"originalValue",source.value("yieldMPa",Json(nullptr))},{"sourceUrls",evidence(source)}};
    }
    Json originalRange=audit.value("temperatureRangeC",Json(nullptr));bool validPair=originalRange.is_array()&&originalRange.size()==2;bool low=validPair&&finite_number(originalRange[0]),high=validPair&&finite_number(originalRange[1]);
    if(!low||!high){
        auto range=thermal_model(source,cls);double a=range.first,b=range.second;if(low){a=originalRange[0].get<double>();b=std::max(b,a);}if(high){b=originalRange[1].get<double>();a=std::min(a,b);}if(finite_number(originalRange))a=b=originalRange.get<double>();
        auto originalKind=audit.value("thermalKind",Json(nullptr));audit["temperatureRangeC"]=Json::array({a,b});audit["thermalKind"]="游戏热失效阈值（估）";
        std::string thermalContext="游戏局部真空/低氧环境的短时热致承载/界面退化范围；升温速率、载荷、暴露时间和涂层未求解。不是熔点，也不是保证服役温度。";
        if(cls=="烧蚀复合材料")thermalContext="指原始树脂/多孔结构开始热解和失去原性能的游戏阈值；不等同烧蚀后炭层极限温度、隔热能力或熔点。";
        if(text(source,"id")=="MAT-046")thermalContext="按未知有机上浆/基体界面先退化的游戏构件处理；不是裸T800纤维的分解温度。";
        if(text(source,"id")=="MAT-043")thermalContext+=" SGL该牌号标真空/惰性气1200°C、氧气450°C；此处900–1200为我们选定的比较模型。";
        estimates["temperatureRangeC"]={{"method","分材料类别的保守游戏热失效区间"},{"basis","结合原audit.state/thermalNote限制制品和气氛；缺少一致热测量时采用公开说明的游戏范围，不补写成材料熔点。"},{"context",thermalContext},{"range",Json::array({a,b})},{"unit","°C"},{"equivalent",true},{"originalThermalKind",originalKind},{"originalValue",originalRange},{"sourceUrls",evidence(source)}};
        if(!originalAudit.is_object()&&!originalAudit.is_null())estimates["temperatureRangeC"]["originalAudit"]=originalAudit;
        out["audit"]=audit;
    }
    out["_comparisonEstimates"]=std::move(estimates);return out;
}
}
