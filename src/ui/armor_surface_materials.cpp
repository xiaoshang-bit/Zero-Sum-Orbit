#include "armor_surface_materials.hpp"
#include <stdexcept>

namespace godot {
namespace {
struct SurfaceStyle {const char* id;const char* family;int kind;std::array<float,3> rgb;float roughness,pattern_scale,carbon_contrast;};
// Explicit visual overrides are intentional: several legacy physical family
// labels describe database grouping rather than visible material chemistry.
// RGB/roughness are game art choices, not measured material constants.
constexpr SurfaceStyle styles[]={
    {"M-01","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"M-02","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"M-03","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"M-04","magnesium-metal",0,{{0.72549020f,0.73333333f,0.70980392f}},0.5000f,1.f,1.0000f},
    {"M-05","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"M-06","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"M-07","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"M-08","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"M-09","niobium-metal",0,{{0.58823529f,0.58431373f,0.62352941f}},0.4200f,1.f,1.0000f},
    {"M-10","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.3000f,1.f,1.0000f},
    {"M-11","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.5500f,1.f,1.0000f},
    {"M-12","copper-bronze-metal",1,{{0.74117647f,0.46666667f,0.31372549f}},0.3400f,1.f,1.0000f},
    {"M-13","beryllium-metal",0,{{0.64705882f,0.66666667f,0.65098039f}},0.5500f,1.f,1.0000f},
    {"M-14","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"MAT-001","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"MAT-002","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"MAT-006","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-007","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-008","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-009","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-010","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-011","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-012","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-013","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-014","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-015","refractory-metal",0,{{0.46666667f,0.48235294f,0.50196078f}},0.4200f,1.f,1.0000f},
    {"MAT-016","refractory-metal",0,{{0.46666667f,0.48235294f,0.50196078f}},0.4200f,1.f,1.0000f},
    {"MAT-017","refractory-metal",0,{{0.46666667f,0.48235294f,0.50196078f}},0.4200f,1.f,1.0000f},
    {"MAT-018","niobium-metal",0,{{0.58823529f,0.58431373f,0.62352941f}},0.4200f,1.f,1.0000f},
    {"MAT-020","refractory-metal",0,{{0.46666667f,0.48235294f,0.50196078f}},0.4200f,1.f,1.0000f},
    {"MAT-021","refractory-metal",0,{{0.46666667f,0.48235294f,0.50196078f}},0.4200f,1.f,1.0000f},
    {"MAT-022","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-023","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-024","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-025","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-026","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-027","copper-bronze-metal",1,{{0.74117647f,0.46666667f,0.31372549f}},0.3400f,1.f,1.0000f},
    {"MAT-028","copper-bronze-metal",1,{{0.74117647f,0.46666667f,0.31372549f}},0.3400f,1.f,1.0000f},
    {"MAT-029","cupronickel-metal",0,{{0.76862745f,0.77254902f,0.72941176f}},0.3600f,1.f,1.0000f},
    {"MAT-030","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-031","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-032","magnesium-metal",0,{{0.72549020f,0.73333333f,0.70980392f}},0.5000f,1.f,1.0000f},
    {"MAT-033","magnesium-metal",0,{{0.72549020f,0.73333333f,0.70980392f}},0.5000f,1.f,1.0000f},
    {"MAT-034","magnesium-metal",0,{{0.72549020f,0.73333333f,0.70980392f}},0.5000f,1.f,1.0000f},
    {"MAT-036","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-037","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-038","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-039","aluminum-particulate-composite",0,{{0.66666667f,0.69803922f,0.70588235f}},0.5200f,1.f,1.0000f},
    {"MAT-040","aluminum-particulate-composite",0,{{0.66666667f,0.69803922f,0.70588235f}},0.5200f,1.f,1.0000f},
    {"MAT-041","aluminum-boron-fiber",0,{{0.67058824f,0.70980392f,0.73333333f}},0.4800f,1.f,1.0000f},
    {"MAT-042","titanium-sic-composite",0,{{0.51372549f,0.54509804f,0.57254902f}},0.5500f,1.f,1.0000f},
    {"MAT-043","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.6200f,1.f,1.0000f},
    {"MAT-044","sic-fiber-ceramic",3,{{0.36470588f,0.37647059f,0.36470588f}},0.7000f,1.f,1.0000f},
    {"MAT-045","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.5500f,1.f,1.0000f},
    {"MAT-046","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.3200f,1.f,1.0000f},
    {"MAT-047","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.7200f,1.f,0.5000f},
    {"MAT-048","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.7400f,1.f,0.4500f},
    {"MAT-049","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.8600f,1.f,0.1800f},
    {"MAT-050","avcoat-ablator",9,{{0.67058824f,0.57254902f,0.44705882f}},0.8600f,1.f,1.0000f},
    {"MAT-051","graphite-solid",6,{{0.21176471f,0.22352941f,0.23137255f}},0.7200f,1.f,1.0000f},
    {"MAT-052","graphite-solid",6,{{0.21176471f,0.22352941f,0.23137255f}},0.7200f,1.f,1.0000f},
    {"MAT-053","boron-carbide-ceramic",3,{{0.21960784f,0.23137255f,0.22352941f}},0.6400f,1.f,1.0000f},
    {"MAT-054","silicon-carbide-ceramic",3,{{0.16078431f,0.16862745f,0.18039216f}},0.5800f,1.f,1.0000f},
    {"MAT-055","silicon-nitride-ceramic",3,{{0.37647059f,0.38823529f,0.37254902f}},0.6200f,1.f,1.0000f},
    {"MAT-056","alumina-ceramic",3,{{0.85882353f,0.84705882f,0.79215686f}},0.6700f,1.f,1.0000f},
    {"MAT-057","fused-silica-glass",10,{{0.69411765f,0.74509804f,0.76470588f}},0.1800f,1.f,1.0000f},
    {"MAT-058","kapton-polyimide",4,{{0.69019608f,0.40784314f,0.14117647f}},0.3800f,1.f,1.0000f},
    {"MAT-059","silica-aerogel",7,{{0.76862745f,0.83921569f,0.87843137f}},0.9100f,1.f,1.0000f},
    {"MAT-060","carbon-aerogel",7,{{0.18823529f,0.20392157f,0.21176471f}},0.9400f,1.f,1.0000f},
    {"MAT-061","sic-aerogel",7,{{0.57647059f,0.60784314f,0.58431373f}},0.9200f,1.f,1.0000f},
    {"MAT-062","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
    {"MAT-063","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"MAT-064","aluminum-metal",0,{{0.73725490f,0.77647059f,0.80000000f}},0.3800f,1.f,1.0000f},
    {"MAT-065","copper-bronze-metal",1,{{0.74117647f,0.46666667f,0.31372549f}},0.3400f,1.f,1.0000f},
    {"MAT-066","gold-metal",2,{{0.84705882f,0.68235294f,0.27450980f}},0.2800f,1.f,1.0000f},
    {"MAT-067","silver-metal",0,{{0.86274510f,0.87843137f,0.87450980f}},0.2200f,1.f,1.0000f},
    {"MAT-068","titanium-metal",0,{{0.57254902f,0.60784314f,0.64313725f}},0.4400f,1.f,1.0000f},
    {"MAT-069","nickel-alloy-metal",0,{{0.68235294f,0.69803922f,0.68235294f}},0.3400f,1.f,1.0000f},
    {"MAT-070","wood-softwood",12,{{0.65490196f,0.51372549f,0.32941176f}},0.7800f,1.f,1.0000f},
    {"MAT-071","wood-oak",12,{{0.54901961f,0.41960784f,0.27058824f}},0.8200f,1.f,1.0000f},
    {"MAT-072","wood-balsa",12,{{0.80000000f,0.70980392f,0.54509804f}},0.8800f,1.f,1.0000f},
    {"MAT-073","hdpe-polymer",4,{{0.11764706f,0.12549020f,0.13333333f}},0.6000f,1.f,1.0000f},
    {"MAT-074","pp-polymer",4,{{0.78039216f,0.80000000f,0.75294118f}},0.5500f,1.f,1.0000f},
    {"MAT-075","pvc-polymer",4,{{0.63529412f,0.67058824f,0.67843137f}},0.5200f,1.f,1.0000f},
    {"MAT-076","abs-polymer",4,{{0.29411765f,0.31372549f,0.32156863f}},0.5500f,1.f,1.0000f},
    {"MAT-077","polycarbonate-polymer",4,{{0.66274510f,0.72941176f,0.75294118f}},0.2200f,1.f,1.0000f},
    {"MAT-078","nylon-polymer",4,{{0.74509804f,0.69803922f,0.58039216f}},0.6500f,1.f,1.0000f},
    {"MAT-079","nylon-polymer",4,{{0.74509804f,0.69803922f,0.58039216f}},0.6500f,1.f,1.0000f},
    {"MAT-080","ptfe-polymer",4,{{0.88235294f,0.88627451f,0.83921569f}},0.7200f,1.f,1.0000f},
    {"MAT-081","peek-polymer",4,{{0.62745098f,0.55294118f,0.40392157f}},0.5800f,1.f,1.0000f},
    {"MAT-082","pom-polymer",4,{{0.84313725f,0.85098039f,0.80392157f}},0.4800f,1.f,1.0000f},
    {"MAT-083","pmma-polymer",4,{{0.71764706f,0.78431373f,0.81568627f}},0.1800f,1.f,1.0000f},
    {"MAT-084","nanocarbon-nonfiber",6,{{0.19215686f,0.21176471f,0.22745098f}},0.4000f,1.f,1.0000f},
    {"MAT-085","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.4800f,1.f,0.6500f},
    {"MAT-086","nanocarbon-nonfiber",6,{{0.19215686f,0.21176471f,0.22745098f}},0.4000f,1.f,1.0000f},
    {"MAT-087","carbon-fiber-shared",8,{{0.15294118f,0.16862745f,0.18431373f}},0.4800f,1.f,0.6500f},
    {"MAT-088","mxene-layered",11,{{0.27058824f,0.31372549f,0.32549020f}},0.4800f,1.f,1.0000f},
    {"MAT-089","mxene-layered",11,{{0.27058824f,0.31372549f,0.32549020f}},0.4800f,1.f,1.0000f},
    {"MAT-090","steel-metal",0,{{0.63529412f,0.65490196f,0.67058824f}},0.3600f,1.f,1.0000f},
};
static_assert(sizeof(styles)/sizeof(styles[0])==99,"Every stock armor material needs an appearance");
ArmorSurfaceMaterial describe(const moonflight::Json& material,const std::string& id){
    ArmorSurfaceMaterial result;result.id=id;result.name=moonflight::text(material,"name",id);
    if(id=="MAT-054"||id=="MAT-044")result.reference_finish=6;
    if(id=="MAT-073")result.reference_finish=8;
    for(const auto& style:styles)if(id==style.id){result.family=style.family;result.kind=style.kind;result.base_rgb=style.rgb;result.roughness=style.roughness;result.pattern_scale=style.pattern_scale;result.carbon_contrast=style.carbon_contrast;return result;}
    // Preserve a usable neutral appearance for an explicitly extended catalog.
    result.family=moonflight::text(material,"family","metal");
    if(result.family=="ceramic")result.kind=3;else if(result.family=="polymer")result.kind=4;else if(result.family=="wood")result.kind=12;
    return result;
}
}
std::vector<ArmorSurfaceMaterial> armor_surface_materials(const moonflight::Catalog& catalog){
    std::vector<ArmorSurfaceMaterial> result;result.reserve(catalog.materials.size());
    for(const auto& entry:catalog.materials.items())result.push_back(describe(entry.value(),entry.key()));
    return result;
}
ArmorSurfaceMaterial armor_surface_material(const moonflight::Catalog& catalog,const std::string& id){
    auto found=catalog.materials.find(id);if(found==catalog.materials.end())throw std::invalid_argument("Unknown armor material: "+id);
    return describe(*found,id);
}
}
