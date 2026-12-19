#include "textures.h"

#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#include "stb_image.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include "sokol_app.h"
#include "util/sokol_imgui.h"

namespace app {

bool decodePng(const unsigned char* data, size_t size, std::vector<unsigned char>& rgba, int& width, int& height) {
    int n = 0;
    stbi_uc* px = stbi_load_from_memory(data, (int)size, &width, &height, &n, 4);
    if (!px) return false;
    rgba.assign(px, px + (size_t)width * height * 4);
    stbi_image_free(px);
    return true;
}

ImTextureID Texture::id() const { return (ImTextureID)simgui_imtextureid(view); }

const Texture& TextureCache::get(const wot::PackageSet& pkgs, const std::string& path) {
    auto it = cache_.find(path);
    if (it != cache_.end()) return it->second;
    Texture& t = cache_[path];
    std::vector<uint8_t> png;
    if (!pkgs.find(path, png)) return t;
    int w = 0, h = 0, n = 0;
    stbi_uc* rgba = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &n, 4);
    if (!rgba) return t;
    sg_image_desc d = {};
    d.width = w;
    d.height = h;
    d.pixel_format = SG_PIXELFORMAT_RGBA8;
    d.data = {rgba, (size_t)w * h * 4};
    d.label = "game-icon";
    t.image = sg_make_image(&d);
    stbi_image_free(rgba);
    sg_view_desc vd = {};
    vd.texture.image = t.image;
    t.view = sg_make_view(&vd);
    if (sg_query_image_state(t.image) != SG_RESOURCESTATE_VALID || sg_query_view_state(t.view) != SG_RESOURCESTATE_VALID) {
        sg_destroy_view(t.view);
        sg_destroy_image(t.image);
        t = Texture();  // out of resources: treat as missing
        return t;
    }
    t.width = w;
    t.height = h;
    return t;
}

const Texture& TextureCache::first(const wot::PackageSet& pkgs, std::initializer_list<std::string> paths) {
    const Texture* last = nullptr;
    for (auto& p : paths) {
        last = &get(pkgs, p);
        if (last->valid()) return *last;
    }
    return *last;
}

void TextureCache::clear() {
    for (auto& kv : cache_)
        if (kv.second.valid()) {
            sg_destroy_view(kv.second.view);
            sg_destroy_image(kv.second.image);
        }
    cache_.clear();
}

}  // namespace app
