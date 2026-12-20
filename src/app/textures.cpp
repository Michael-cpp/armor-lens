#include "textures.h"

#include <algorithm>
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
    return get(pkgs, path, TexEffect::None);
}

const Texture& TextureCache::get(const wot::PackageSet& pkgs, const std::string& path, TexEffect effect) {
    std::string key = path + "#" + std::to_string((int)effect);
    auto it = cache_.find(key);
    if (it != cache_.end()) return it->second;
    Texture& t = cache_[key];
    std::vector<uint8_t> png;
    if (!pkgs.find(path, png)) return t;
    int w = 0, h = 0, n = 0;
    stbi_uc* rgba = stbi_load_from_memory(png.data(), (int)png.size(), &w, &h, &n, 4);
    if (!rgba) return t;
    for (size_t i = 0, count = (size_t)w * h; i < count && effect != TexEffect::None; ++i) {
        stbi_uc* px = rgba + i * 4;
        if (effect == TexEffect::Screen) {
            // Screen blending adds light: black adds nothing. With normal alpha blending the same
            // result (on a dark background) comes from alpha = brightest channel, color / alpha.
            float a = px[3] / 255.0f;
            float r = px[0] / 255.0f * a, g = px[1] / 255.0f * a, b = px[2] / 255.0f * a;
            float m = std::max({r, g, b});
            px[3] = (stbi_uc)(m * 255 + 0.5f);
            if (m > 0) {
                px[0] = (stbi_uc)(r / m * 255 + 0.5f);
                px[1] = (stbi_uc)(g / m * 255 + 0.5f);
                px[2] = (stbi_uc)(b / m * 255 + 0.5f);
            }
        } else if (effect == TexEffect::Bright130) {
            for (int c = 0; c < 3; ++c) px[c] = (stbi_uc)std::min(255, px[c] * 13 / 10);
        }
    }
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

const Texture& TextureCache::first(const wot::PackageSet& pkgs, const std::vector<std::string>& paths, TexEffect effect) {
    const Texture* last = nullptr;
    for (auto& p : paths) {
        last = &get(pkgs, p, effect);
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
