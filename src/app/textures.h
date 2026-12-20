// PNG images from the game packages, decoded with stb_image and uploaded as sokol textures.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "imgui.h"
#include "pkg.h"
#include "sokol_gfx.h"

namespace app {

// Decodes a PNG to RGBA8. Returns false if the data is not a readable PNG.
bool decodePng(const unsigned char* data, size_t size, std::vector<unsigned char>& rgba, int& width, int& height);

struct Texture {
    sg_image image = {};
    sg_view view = {};
    int width = 0, height = 0;
    bool valid() const { return width > 0; }
    ImTextureID id() const;
};

// Pixel transforms applied once when a texture is loaded.
enum class TexEffect {
    None,
    Screen,      // for CSS `mix-blend-mode: screen`: alpha = brightest channel, color / alpha
    Bright130,   // CSS `filter: brightness(1.3)`
};

class TextureCache {
public:
    const Texture& get(const wot::PackageSet& pkgs, const std::string& path, TexEffect effect);
    // The texture for a package path, loaded on first use. Missing or broken files give an
    // invalid texture (and are not retried).
    const Texture& get(const wot::PackageSet& pkgs, const std::string& path);
    // The first path that exists.
    const Texture& first(const wot::PackageSet& pkgs, const std::vector<std::string>& paths, TexEffect effect = TexEffect::None);
    void clear();

private:
    std::map<std::string, Texture> cache_;
};

}  // namespace app
