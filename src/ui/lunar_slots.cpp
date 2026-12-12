#include "lunar_slots.hpp"
#include "core/part_limits.hpp"
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <atomic>
#include <filesystem>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#endif
namespace godot {
namespace {
constexpr uint64_t document_limit(bool blueprint) {
    return blueprint?moonflight::MAX_BLUEPRINT_TEXT_BYTES:moonflight::MAX_FLIGHT_SAVE_BYTES;
}
void require_document_size(uint64_t bytes,bool blueprint) {
    if(bytes>document_limit(blueprint))
        throw std::runtime_error("文件超过"+std::to_string(document_limit(blueprint)/(1024*1024))+" MiB");
}
bool flight_document(const moonflight::Json& payload) {
    const auto format=payload.find("format");
    return format!=payload.end()&&format->is_string()&&format->get_ref<const std::string&>()=="orbital-flight-save";
}
void store(const String& path,const moonflight::Json& payload,bool blueprint) {
    const auto bytes=payload.dump();
    require_document_size(bytes.size(),blueprint);
    const auto target=std::filesystem::u8path(path.utf8().get_data());
    std::filesystem::create_directories(target.parent_path());
    static std::atomic<uint64_t> sequence{0};
    auto temporary=target;
    temporary+="."+std::to_string(OS::get_singleton()->get_process_id())+"."+std::to_string(++sequence)+".tmp";
    try {
        std::ofstream out(temporary,std::ios::binary|std::ios::trunc);
        out.exceptions(std::ios::badbit|std::ios::failbit);
        out.write(bytes.data(),std::streamsize(bytes.size()));
        out.close();
#ifdef _WIN32
        if(!MoveFileExW(temporary.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
            throw std::system_error(int(GetLastError()),std::system_category(),"保存失败");
#else
        std::filesystem::rename(temporary,target);
#endif
    } catch(...) {
        std::error_code ignored;
        std::filesystem::remove(temporary,ignored);
        throw;
    }
}
}
String lunar_directory(bool blueprint) {
    auto* os=OS::get_singleton();
    String root=os->get_executable_path().get_base_dir();
    if(os->get_cmdline_user_args().has("--self-test"))
        root=ProjectSettings::get_singleton()->globalize_path("user://slot-tests").path_join(String::num_int64(os->get_process_id()));
    return root.path_join("Data").path_join(blueprint?"Blueprints":"Saves");
}
String lunar_slot_path(bool blueprint,int index) {
    if(index<0 || index>=8) throw std::out_of_range("槽位不存在");
    return lunar_directory(blueprint).path_join("0"+String::num_int64(index+1)+(blueprint?".ship.json":".save.json"));
}
String lunar_quick_path() {return lunar_directory(false).path_join("quick.save.json");}
moonflight::Json read_lunar_document(const String& path) {
    auto file=FileAccess::open(path,FileAccess::READ);
    if(file.is_null()) throw std::runtime_error("无法读取文件");
    const auto length=file->get_length();
    require_document_size(length,false);
    // Import filenames are arbitrary. Read a bounded byte buffer, then use the
    // document format, rather than its suffix, to apply the blueprint limit.
    const auto bytes=file->get_buffer(int64_t(length));
    if(uint64_t(bytes.size())!=length||file->get_length()!=length)
        throw std::runtime_error("文件读取不完整或已发生变化");
    if(bytes.is_empty()) throw std::runtime_error("文件为空");
    auto payload=moonflight::Json::parse(bytes.ptr(),bytes.ptr()+bytes.size());
    require_document_size(length,!flight_document(payload));
    return payload;
}
void write_lunar_slot(bool blueprint,int index,const String& name,const moonflight::Json& payload) {
    const auto title=name.strip_edges().substr(0,40);
    if(title.is_empty()) throw std::invalid_argument("请输入保存名称");
    auto data=payload;
    data["slotName"]=title.utf8().get_data();
    if(blueprint) data["name"]=title.utf8().get_data();
    store(lunar_slot_path(blueprint,index),data,blueprint);
}
void write_lunar_quick(const moonflight::Json& payload) {store(lunar_quick_path(),payload,false);}
}
