#include "decal_assets.hpp"
#include "core/decal_catalog.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>

using namespace moonflight;
namespace godot {
const std::vector<std::string>& decal_ids() {
    static const auto ids=[] {
        std::vector<std::string> out;
        for(const auto& e:decal_library)out.emplace_back(e.id);
        return out;
    }();
    return ids;
}

String decal_name(const std::string& id) {
    const auto* entry=decal_info(id);
    return entry?String::utf8(entry->name):String();
}

String decal_style(const std::string& id) {
    const auto* entry=decal_info(id);
    constexpr const char* labels[]={"简洁","多色","精细"};
    return entry?String::utf8(labels[entry->style]):String();
}

Ref<Texture2D> decal_texture(MoonFlightApp* app,const std::string& id,double pixels) {
    if(!app||id.empty()||id.size()>32)return {};
    const auto* entry=decal_info(id);
    if(!entry)return {};
    // Keep only a small gallery image until the mark is actually painted.
    // Upgrade on zoom, retaining a single mipmapped texture per design.
    const int edge=pixels<=128?192:pixels<=384?512:pixels<=768?1024:2048;
    const String key=String::utf8(id.c_str());
    Dictionary cache=app->get_meta("decal_texture_cache",Dictionary());
    if(cache.has(key)){
        Ref<Texture2D> current=cache[key];
        if(current.is_valid()&&std::max(current->get_width(),current->get_height())>=edge-1)
            return current;
    }
    const auto bytes=FileAccess::get_file_as_bytes(String("res://data/decals/")+key+".svg");
    Ref<Image> image;image.instantiate();
    const float scale=float(edge)/std::max(entry->width,entry->height);
    if(bytes.is_empty()||image->load_svg_from_buffer(bytes,scale)!=OK||image->is_empty()){
        ERR_PRINT(String("Cannot render decal ")+key);
        return {};
    }
    image->convert(Image::FORMAT_RGBA8);
    image->fix_alpha_edges();
    image->generate_mipmaps();
    Ref<Texture2D> texture=ImageTexture::create_from_image(image);
    cache[key]=texture;
    app->set_meta("decal_texture_cache",cache);
    return texture;
}
double decal_price(MoonFlightApp*,const std::string& id,double width) {
    const auto* entry=decal_info(id);
    return entry?decal_cost(id,width,width*entry->ratio()):0.;
}
}
