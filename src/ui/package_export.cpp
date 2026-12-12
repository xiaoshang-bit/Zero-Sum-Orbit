#include "godot/app.hpp"
#include "core/version.hpp"
#include "ui/designer_exports.hpp"
#include <godot_cpp/classes/zip_packer.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/image.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value){return String::utf8(value.c_str());}
struct ExportScratch {
    String base;
    ExportScratch(){auto stamp=Time::get_singleton()->get_ticks_usec();for(uint64_t attempt=0;;++attempt){base="user://.developer-export-"+String::num_uint64(stamp)+"-"+String::num_uint64(attempt);bool occupied=false;for(auto suffix:{"-preview.png","-sheet.png","-sheet.png.json"})occupied=occupied||FileAccess::file_exists(base+suffix);if(!occupied)break;}}
    ~ExportScratch(){for(auto suffix:{"-preview.png","-sheet.png","-sheet.png.json"}){auto path=base+suffix;if(FileAccess::file_exists(path))DirAccess::remove_absolute(ProjectSettings::get_singleton()->globalize_path(path));}}
    PackedByteArray read(const String& suffix){auto file=FileAccess::open(base+suffix,FileAccess::READ);if(file.is_null()||file->get_length()>64*1024*1024)throw std::runtime_error("Cannot read generated developer export");return file->get_buffer(file->get_length());}
};
}
void MoonFlightApp::export_part_zip(String path){
    if(!designer)throw std::runtime_error("Please create a part first");const auto bundle=export_part_package(designer->project);const auto geometry=project_svg(designer->project);
    // ZIP and stand-alone buttons share one renderer. That renderer streams one
    // bounded frame per pass, retains the body and per-vertex gas opacity, and
    // produces the same 32-frame timing manifest for both export paths.
    ExportScratch scratch;
    const bool plume_only=text(designer->project,"partType")=="plume";
    if(!designer_export_asset(this,"save_dev_packagesheet",scratch.base+"-sheet.png"))throw std::runtime_error("Developer animation export was not handled");
    if(plume_only){Ref<Image> sheet;sheet.instantiate();if(sheet->load(scratch.base+"-sheet.png")!=OK)throw std::runtime_error("Cannot read plume preview");auto preview=sheet->get_region(Rect2i(0,0,192,192));preview->resize(512,512,Image::INTERPOLATE_LANCZOS);if(preview->save_png(scratch.base+"-preview.png")!=OK)throw std::runtime_error("Cannot save plume preview");}
    else if(!designer_export_asset(this,"save_dev_png",scratch.base+"-preview.png"))throw std::runtime_error("Developer preview export was not handled");
    const auto& effects=designer->project.at("effects");auto plume=effects.contains("plume")?effects.at("plume"):default_plume("none",number(designer->project["properties"],"width",2));double duration=number(plume,"loopSeconds",2);
    Ref<ZIPPacker> pack;pack.instantiate();if(pack->open(path)!=OK)throw std::runtime_error("Cannot create ZIP");
    auto add=[&](const String& name,const PackedByteArray& bytes){if(pack->start_file(name)!=OK||pack->write_file(bytes)!=OK||pack->close_file()!=OK)throw std::runtime_error("ZIP member write failed");};auto json=[&](const char* name,const Json& data){add(name,u(data.dump(2)).to_utf8_buffer());};
    // The import limit applies to bytes on disk, so preserve the validated compact budget.
    add("part.partpack.json",u(bundle.dump()).to_utf8_buffer());if(!plume_only)add("geometry.svg",u(geometry).to_utf8_buffer());add("preview.png",scratch.read("-preview.png"));json("plume-animation.json",plume);add("plume-spritesheet.png",scratch.read("-sheet.png"));add("plume-spritesheet.png.json",scratch.read("-sheet.png.json"));json("review.json",bundle["review"]);
    add("README.txt",u(std::string(APP_NAME)+" · 零件资料包\npart.partpack.json 是完整项目。geometry.svg / preview.png 是外形预览。\nplume-animation.json 保存完整循环参数；plume-spritesheet.png 是包含零件本体的 32 帧序列（8 列 × 4 行，行优先），循环时长 "+std::to_string(duration)+" s；plume-spritesheet.png.json 保存尺寸与帧率。\n不含尾焰的零件以静态本体表示，enabled=false。\n坐标单位 m，X 向右、Y 向下，角度顺时针。\n状态保留 pending-review；导入编辑器不会自动登记到运行目录。\n").to_utf8_buffer());if(pack->close()!=OK)throw std::runtime_error("ZIP finalization failed");
}
}
