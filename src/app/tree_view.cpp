#include "tree_view.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace app {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kTopBar = 44;
constexpr float kSidebarX = 22;
constexpr float kTreeX0 = 112;
constexpr float kStripRowH = 44;  // strip: one premium row and one other row, same for every nation

const ImU32 kLineColor = IM_COL32(118, 123, 130, 170);
const ImU32 kNameColor = IM_COL32(178, 182, 188, 255);
const ImU32 kTierColor = IM_COL32(150, 154, 160, 255);
const ImU32 kGold = IM_COL32(232, 190, 110, 255);

std::string lower(const std::string& s) { return lowerUtf8(s); }

// Draws `tex` to fill the rectangle, cropping to keep the aspect ratio.
void imageCover(ImDrawList* dl, const Texture& tex, ImVec2 a, ImVec2 b, ImU32 tint = IM_COL32_WHITE) {
    if (!tex.valid()) return;
    float rw = b.x - a.x, rh = b.y - a.y, ta = (float)tex.width / tex.height, ra = rw / rh;
    ImVec2 uv0(0, 0), uv1(1, 1);
    if (ra > ta) { float v = ta / ra; uv0.y = (1 - v) / 2; uv1.y = 1 - uv0.y; }
    else { float u = ra / ta; uv0.x = (1 - u) / 2; uv1.x = 1 - uv0.x; }
    dl->AddImage(tex.id(), a, b, uv0, uv1, tint);
}

// Draws `tex` centered at c, scaled to fit w x h.
void imageFit(ImDrawList* dl, const Texture& tex, ImVec2 c, float w, float h, ImU32 tint = IM_COL32_WHITE) {
    if (!tex.valid()) return;
    float s = std::min(w / tex.width, h / tex.height);
    float hw = tex.width * s / 2, hh = tex.height * s / 2;
    dl->AddImage(tex.id(), ImVec2(c.x - hw, c.y - hh), ImVec2(c.x + hw, c.y + hh), ImVec2(0, 0), ImVec2(1, 1), tint);
}

// Draws `tex` fitted into w x h around c, faded by an elliptical mask like the CSS
// radial-gradient(rx ry at cx cy, black 0%, transparent 100%) the game uses for its node hover.
// All mask values are fractions of the box. Per-vertex alpha on a fine grid gives the falloff.
void imageRadialMask(ImDrawList* dl, const Texture& tex, ImVec2 c, float w, float h, float cx = 0.60f,
                     float cy = 0.5365f, float rx = 0.617f, float ry = 0.375f) {
    if (!tex.valid()) return;
    float s = std::min(w / tex.width, h / tex.height);
    float bw = tex.width * s, bh = tex.height * s;
    ImVec2 a(c.x - bw / 2, c.y - bh / 2);
    const int n = 24;
    dl->PushTexture(tex.id());
    dl->PrimReserve(n * n * 6, (n + 1) * (n + 1));
    unsigned int base = dl->_VtxCurrentIdx;
    for (int j = 0; j <= n; ++j)
        for (int i = 0; i <= n; ++i) {
            float u = (float)i / n, v = (float)j / n;
            float du = (u - cx) / rx, dv = (v - cy) / ry;
            float alpha = std::clamp(1.0f - std::sqrt(du * du + dv * dv), 0.0f, 1.0f);
            dl->PrimWriteVtx(ImVec2(a.x + u * bw, a.y + v * bh), ImVec2(u, v), IM_COL32(255, 255, 255, (int)(alpha * 255)));
        }
    for (int j = 0; j < n; ++j)
        for (int i = 0; i < n; ++i) {
            unsigned int k = base + j * (n + 1) + i;
            dl->PrimWriteIdx((ImDrawIdx)k);
            dl->PrimWriteIdx((ImDrawIdx)(k + 1));
            dl->PrimWriteIdx((ImDrawIdx)(k + n + 1));
            dl->PrimWriteIdx((ImDrawIdx)(k + 1));
            dl->PrimWriteIdx((ImDrawIdx)(k + n + 2));
            dl->PrimWriteIdx((ImDrawIdx)(k + n + 1));
        }
    dl->PopTexture();
}

void text(ImDrawList* dl, ImFont* f, float size, ImVec2 p, ImU32 col, const std::string& s) {
    dl->AddText(f, size, p, col, s.c_str());
}

ImVec2 textSize(ImFont* f, float size, const std::string& s) {
    return f->CalcTextSizeA(size, FLT_MAX, 0, s.c_str());
}

bool isTechnicalEntry(const std::string& id) {
    static const char* markers[] = {"MapsTraining", "Dummy", "_bot", "Bot_", "Pillbox", "Bomber", "Env_"};
    for (auto m : markers)
        if (id.find(m) != std::string::npos) return true;
    return false;
}

}  // namespace

void TreeView::reset() {
    scroll_.clear();
    scrollTarget_.clear();
    extras_.clear();
    hovered_.clear();
    highlight_.clear();
    search_[0] = 0;
}

void TreeView::selectNation(const std::string& nation) {
    // nation_ is an index into game->nations; resolved in draw()
    pendingNation_ = nation;
}

const TreeView::NationExtras& TreeView::extras(Context& ctx, const std::string& nation) {
    auto it = extras_.find(nation);
    if (it != extras_.end()) return it->second;
    NationExtras& e = extras_[nation];
    Game& g = *ctx.game;
    const wot::NationTree& t = g.trees[nation];
    for (auto& n : t.premium.nodes)
        if (const wot::VehicleInfo* v = g.info(n.id)) e.premium[v->tier].push_back({n.id, v->tier});
    for (auto& v : g.vehicles) {
        if (v.nation != nation || t.research.find(v.id) || t.premium.find(v.id) || isTechnicalEntry(v.id)) continue;
        e.other[v.tier].push_back({v.id, v.tier});
    }
    for (auto& kv : e.premium)
        std::stable_sort(kv.second.begin(), kv.second.end(), [&](const StripItem& a, const StripItem& b) {
            return t.premium.find(a.id)->row < t.premium.find(b.id)->row;
        });
    for (auto& kv : e.other)
        std::sort(kv.second.begin(), kv.second.end(), [&](const StripItem& a, const StripItem& b) {
            return g.displayName(a.id) < g.displayName(b.id);
        });
    for (auto& kv : e.premium) e.maxPremium = std::max(e.maxPremium, (int)kv.second.size());
    for (auto& kv : e.other) e.maxOther = std::max(e.maxOther, (int)kv.second.size());
    return e;
}

void TreeView::focusVehicle(Context& ctx, const std::string& id) {
    const wot::VehicleInfo* v = ctx.game->info(id);
    if (!v) return;
    selectNation(v->nation);
    float target = (v->tier - 0.5f) * columnWidth_ - viewWidth_ / 2;
    float maxScroll = std::max(0.0f, columns_ * columnWidth_ - viewWidth_);
    scrollTarget_[v->nation] = std::clamp(target, 0.0f, maxScroll);
    highlight_ = id;
    highlightUntil_ = ImGui::GetTime() + 2.5;
}

std::string TreeView::draw(Context& ctx) {
    Game& g = *ctx.game;
    if (!pendingNation_.empty()) {
        auto it = std::find(g.nations.begin(), g.nations.end(), pendingNation_);
        if (it != g.nations.end()) nation_ = (int)(it - g.nations.begin());
        pendingNation_.clear();
    }
    nation_ = std::clamp(nation_, 0, (int)g.nations.size() - 1);

    ImGuiIO& io = ImGui::GetIO();
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##tree", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // background
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, H), IM_COL32(27, 30, 36, 255));
    imageCover(dl, ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/background.png"), ImVec2(0, kTopBar), ImVec2(W, H));

    const std::string& nation = g.nations[nation_];
    const NationExtras& ex = extras(ctx, nation);
    (void)ex;
    float stripH = 12 + kStripRowH + 12 + kStripRowH + 8;  // fixed: does not change between nations
    float stripTop = H - stripH;

    std::string clicked;
    std::string c = drawTopBar(ctx);
    if (!c.empty()) clicked = c;
    drawSidebar(ctx, kTopBar, stripTop);
    c = drawTree(ctx, kTreeX0, W - 34, kTopBar, stripTop, std::min(stripTop, panelTop_));
    if (!c.empty()) clicked = c;
    c = drawPanel(ctx, kTreeX0, W - 34, stripTop, H);
    if (!c.empty()) clicked = c;

    ImGui::End();
    return clicked;
}

std::string TreeView::drawTopBar(Context& ctx) {
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetIO().DisplaySize.x;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, kTopBar), IM_COL32(18, 20, 24, 235));
    dl->AddLine(ImVec2(0, kTopBar), ImVec2(W, kTopBar), IM_COL32(60, 64, 70, 255));
    text(dl, ctx.fonts.bold, 15, ImVec2(kSidebarX, 13), IM_COL32(220, 222, 226, 255), "ARMOR-LENS");
    float x = kSidebarX + textSize(ctx.fonts.bold, 15, "ARMOR-LENS").x + 14;
    dl->AddLine(ImVec2(x, 12), ImVec2(x, kTopBar - 12), IM_COL32(70, 74, 80, 255));
    text(dl, ctx.fonts.bold, 15, ImVec2(x + 14, 13), IM_COL32(120, 124, 130, 255), tr("TECH TREE"));

    // search field and settings, in the game's UI-kit style: a medium input (30 rem, 18 rem text,
    // warm grey that brightens on focus) with the kit's magnifier; the game's main-menu gear for settings.
    std::string clicked;
    ImGuiIO& io = ImGui::GetIO();
    const float rem = std::max(0.75f, io.DisplaySize.y / 1080.0f);
    const float fieldH = 30 * rem, gear = 30 * rem, searchW = 280 * rem;
    const float fy = (kTopBar - fieldH) / 2;
    const float fx = W - 20 - gear - 12 - searchW;
    const ImU32 secondary = IM_COL32(178, 175, 171, 255), primary = IM_COL32(236, 232, 224, 255);

    ImGui::PushFont(ctx.fonts.ui, 18 * rem * 0.9f);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(30 * rem, (fieldH - ImGui::GetFontSize()) / 2));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 90));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 110));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 130));
    ImGui::PushStyleColor(ImGuiCol_Text, primary);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, IM_COL32(178, 175, 171, 150));
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, IM_COL32(178, 175, 171, 110));
    ImGui::SetCursorPos(ImVec2(fx, fy));
    ImGui::SetNextItemWidth(searchW);
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 40));
    ImGui::InputTextWithHint("##search", tr("Search vehicle"), search_, sizeof search_);
    ImGui::PopStyleColor();
    bool searchActive = ImGui::IsItemActive();
    bool searchHovered = ImGui::IsItemHovered();
    ImVec2 fa = ImGui::GetItemRectMin(), fb = ImGui::GetItemRectMax();
    if (searchActive || searchHovered)  // brighter border on hover / focus
        dl->AddRect(fa, fb, IM_COL32(255, 255, 255, searchActive ? 110 : 70), 2);
    const Texture& mag = ctx.textures.first(*g.pkgs, {"gui/maps/icons/ui_kit/input/icons/search_upscale.png",
                                                      "gui/maps/icons/components/input/search_large.png"});  // Lesta
    imageFit(dl, mag, ImVec2(fa.x + 15 * rem, (fa.y + fb.y) / 2), 16 * rem, 16 * rem,
             searchActive ? primary : (searchHovered ? IM_COL32(210, 206, 200, 255) : secondary));
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    ImVec2 under(fa.x, fb.y + 3);

    // settings: the game's gear icon
    ImGui::SetCursorPos(ImVec2(W - 20 - gear, (kTopBar - gear) / 2));
    if (ImGui::InvisibleButton("##settings", ImVec2(gear, gear))) settingsRequested = true;
    bool gearHovered = ImGui::IsItemHovered();
    ImVec2 ga = ImGui::GetItemRectMin(), gb = ImGui::GetItemRectMax();
    if (gearHovered) dl->AddRectFilled(ga, gb, IM_COL32(255, 255, 255, 18), 2);
    // The game's main-menu gear: cell (2,2) of the footer icon atlas (4 x 5 cells of 64 px).
    const Texture& footer = ctx.textures.get(*g.pkgs, "gui/maps/icons/header_footer/footer_upscale.png");
    const Texture& lestaGear = ctx.textures.get(*g.pkgs, "gui/maps/icons/buttons/settings.png");  // Lesta: a single 14 px icon
    ImVec2 gc((ga.x + gb.x) / 2, (ga.y + gb.y) / 2);
    ImU32 gearTint = gearHovered ? IM_COL32_WHITE : IM_COL32(215, 215, 215, 255);
    if (footer.valid()) {
        float r = 11 * rem;
        dl->AddImage(footer.id(), ImVec2(gc.x - r, gc.y - r), ImVec2(gc.x + r, gc.y + r), ImVec2(128.0f / 256, 128.0f / 320),
                     ImVec2(192.0f / 256, 192.0f / 320), gearTint);
    } else if (lestaGear.valid()) {
        imageFit(dl, lestaGear, gc, 16 * rem, 16 * rem, gearTint);
    } else {  // drawn: a ring with teeth
        float r = 7 * rem;
        for (int t = 0; t < 8; ++t) {
            float a = t * 3.14159265f / 4;
            dl->AddLine(ImVec2(gc.x + cosf(a) * r, gc.y + sinf(a) * r), ImVec2(gc.x + cosf(a) * (r + 3 * rem), gc.y + sinf(a) * (r + 3 * rem)), gearTint, 2.5f * rem);
        }
        dl->AddCircle(gc, r, gearTint, 0, 2.5f * rem);
    }
    if (gearHovered) ImGui::SetTooltip("%s", tr("Settings"));

    // a newer release: a small notice left of the search field, opening the settings
    if (!updateNotice.empty()) {
        float fs = 15 * rem;
        ImVec2 ts = ctx.fonts.bold->CalcTextSizeA(fs, FLT_MAX, 0, updateNotice.c_str());
        float pw = ts.x + 24 * rem, px = fx - 12 * rem - pw;
        ImGui::SetCursorPos(ImVec2(px, fy));
        if (ImGui::InvisibleButton("##update", ImVec2(pw, fieldH))) settingsRequested = true;
        bool hov = ImGui::IsItemHovered();
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        dl->AddRectFilled(a, b, hov ? IM_COL32(226, 112, 42, 255) : IM_COL32(190, 90, 30, 230), 2);
        dl->AddText(ctx.fonts.bold, fs, ImVec2(a.x + 12 * rem, a.y + (fieldH - ts.y) / 2), IM_COL32(255, 242, 228, 255), updateNotice.c_str());
        if (hov) ImGui::SetTooltip("%s", tr("A new version is available"));
    }

    std::string needle = lower(search_);
    if (!needle.empty()) {
        struct Hit { std::string id; std::string name; int tier; std::string nation; };
        std::vector<Hit> hits;
        for (auto& v : g.vehicles) {
            if (isTechnicalEntry(v.id)) continue;
            std::string name = g.displayName(v.id, false);
            if (lower(name).find(needle) != std::string::npos || lower(v.id).find(needle) != std::string::npos)
                hits.push_back({v.id, name, v.tier, v.nation});
            if (hits.size() >= 14) break;
        }
        ImGui::SetNextWindowPos(under);
        ImGui::SetNextWindowSize(ImVec2(searchW, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 2);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(20, 22, 26, 245));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 40));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(255, 255, 255, 22));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(255, 255, 255, 34));
        ImGui::Begin("##searchresults", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
        if (hits.empty()) ImGui::TextDisabled("%s", tr("No vehicles found"));
        for (auto& h : hits) {
            ImGui::PushID(h.id.c_str());
            const Texture& flag = nationFlag(ctx, h.nation);
            ImVec2 p = ImGui::GetCursorScreenPos();
            bool sel = ImGui::Selectable("##hit", false, 0, ImVec2(0, 22));
            ImDrawList* wl = ImGui::GetWindowDrawList();
            imageFit(wl, flag, ImVec2(p.x + 14, p.y + 11), 26, 18);
            text(wl, ctx.fonts.bold, 13, ImVec2(p.x + 34, p.y + 3), kTierColor, romanTier(h.tier));
            text(wl, ctx.fonts.ui, 15, ImVec2(p.x + 66, p.y + 2), IM_COL32(220, 222, 226, 255), h.name);
            if (sel) {
                focusVehicle(ctx, h.id);
                search_[0] = 0;
            }
            ImGui::PopID();
        }
        ImGui::End();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(2);
        if (!searchActive && ImGui::IsKeyPressed(ImGuiKey_Escape)) search_[0] = 0;
    }
    return clicked;
}

void TreeView::drawSidebar(Context& ctx, float top, float bottom) {
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string& nation = g.nations[nation_];
    std::string title = g.nationName(nation);
    title = upperUtf8(title);
    text(dl, ctx.fonts.title, 30, ImVec2(kSidebarX, top + 62), IM_COL32(235, 236, 238, 255), title);

    // Like the game: flags are 66x46 rem, 56 rem apart, where the game's rem is window height / 1080
    // (measured against an in-game screenshot). The selected one is drawn at brightness(1.3) over
    // nation_highlight.png (249x168 rem at -47,-61, mix-blend-mode: screen), which includes the arrow.
    const float rem = ImGui::GetIO().DisplaySize.y / 1080.0f;
    float y0 = top + 62 + 120 * rem;
    float step = std::min(56 * rem, (bottom - 8 - y0) / std::max<size_t>(1, g.nations.size()));
    float k = step / 56;  // = rem, unless the window is too short for all flags
    float fw = 66 * k, fh = 46 * k;
    const Texture& glow = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/nation_highlight.png", TexEffect::Screen);
    for (size_t i = 0; i < g.nations.size(); ++i) {
        ImVec2 a(kSidebarX + 2, y0 + i * step), b(a.x + fw, a.y + fh);
        bool selected = (int)i == nation_;
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID((int)i);
        bool underPanel = ImGui::GetIO().MousePos.y >= panelTop_;  // the expanded panel covers it
        bool clicked = ImGui::InvisibleButton("##flag", ImVec2(fw, fh)) && !underPanel;
        bool hovered = ImGui::IsItemHovered() && !underPanel;
        ImGui::PopID();
        if (selected && glow.valid())
            dl->AddImage(glow.id(), ImVec2(a.x - 47 * k, a.y - 61 * k), ImVec2(a.x + (249 - 47) * k, a.y + (168 - 61) * k));
        const Texture& flag = nationFlag(ctx, g.nations[i], selected || hovered ? TexEffect::Bright130 : TexEffect::None);
        if (flag.valid()) dl->AddImage(flag.id(), a, b);
        if (hovered) ImGui::SetTooltip("%s", g.nationName(g.nations[i]).c_str());
        if (clicked) nation_ = (int)i;
    }
}

void TreeView::drawRuler(Context& ctx, float x0, float x1, float y) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string& nation = ctx.game->nations[nation_];
    float scroll = scroll_[nation];
    dl->PushClipRect(ImVec2(x0, y - 20), ImVec2(x1, y + 30), true);
    for (float x = x0; x < x1; x += 6) dl->AddRectFilled(ImVec2(x, y + 15), ImVec2(x + 2, y + 16), IM_COL32(110, 114, 120, 200));
    for (int c = 1; c <= columns_; ++c) {
        float cx = x0 + (c - 0.5f) * columnWidth_ - scroll;
        float bx = x0 + c * columnWidth_ - scroll;
        dl->AddLine(ImVec2(bx, y + 11), ImVec2(bx, y + 19), IM_COL32(110, 114, 120, 200));
        const char* r = romanTier(c);
        ImVec2 ts = textSize(ctx.fonts.title, 18, r);
        text(dl, ctx.fonts.title, 18, ImVec2(cx - ts.x / 2, y - 10), IM_COL32(200, 203, 208, 255), r);
        if (c == 11) {
            ImVec2 ns = textSize(ctx.fonts.bold, 12, tr("NEW TIER"));
            text(dl, ctx.fonts.bold, 12, ImVec2(cx - ns.x / 2, y + 22), IM_COL32(220, 222, 226, 255), tr("NEW TIER"));
        }
    }
    dl->PopClipRect();

    // scroll arrows
    float maxScroll = std::max(0.0f, columns_ * columnWidth_ - viewWidth_);
    float& target = scrollTarget_[nation];
    auto arrow = [&](const char* id, float x, int dir) {
        ImGui::SetCursorScreenPos(ImVec2(x - 12, y - 6));
        bool can = dir < 0 ? target > 0.5f : target < maxScroll - 0.5f;
        if (ImGui::InvisibleButton(id, ImVec2(24, 30)) && can)
            target = std::clamp(target + dir * columnWidth_, 0.0f, maxScroll);
        ImU32 col = !can ? IM_COL32(80, 84, 90, 255) : ImGui::IsItemHovered() ? IM_COL32(255, 120, 90, 255) : IM_COL32(220, 110, 85, 255);
        text(dl, ctx.fonts.title, 26, ImVec2(x - 6, y - 8), col, dir < 0 ? "<" : ">");
    };
    arrow("##left", x0 - 26, -1);
    arrow("##right", x1 + 16, +1);
}

bool TreeView::drawNode(Context& ctx, const wot::VehicleInfo& v, float cx, float cy, float rowH, bool premiumStyle) {
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Node metrics were measured against the game at 991 px window height (rem 0.9176); like the
    // game, they scale with rem (window height / 1080).
    const float u = ImGui::GetIO().DisplaySize.y / 1080.0f / 0.9176f;
    const float imgW = 80 * u, imgH = 64 * u;  // the x120x96 render at 2/3 size, like the game's nodes
    float half = std::min(30.0f * u, rowH / 2 - 1);  // never taller than the row: one node hovered at a time
    ImVec2 hitA(cx - 50 * u, cy - half), hitB(cx + 90 * u, cy + half);
    ImGui::SetCursorScreenPos(hitA);
    ImGui::PushID(v.id.c_str());
    bool clicked = ImGui::InvisibleButton("##node", ImVec2(hitB.x - hitA.x, hitB.y - hitA.y));
    bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (hovered) hovered_ = v.id;

    ImVec2 imgC(cx, cy - 2 * u);
    if (hovered) {
        // The game's dotted hover floor in the node box, faded by the game's radial mask (tech tree CSS).
        // Box measured against a game screenshot (1920 px): 110 x 88, centered 10 px right of the tank.
        const Texture& floor = ctx.textures.get(*g.pkgs, premiumStyle ? "gui/maps/icons/tech_tree/vehicle_hover_premium.png"
                                                                      : "gui/maps/icons/tech_tree/vehicle_hover.png");
        imageRadialMask(dl, floor, ImVec2(imgC.x + 10 * u, imgC.y - 1 * u), 110 * u, 88 * u);
    }
    if (v.id == highlight_ && ImGui::GetTime() < highlightUntil_) {
        float a = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 8);
        dl->AddRect(hitA, hitB, IM_COL32(255, 200, 110, (int)(120 + 120 * a)), 6.0f, 2.0f);
    }
    const Texture& icon = ctx.textures.first(*g.pkgs, {vehicleIconPath(v), vehicleIconFallback(v)});
    imageFit(dl, icon, imgC, imgW, imgH, hovered ? IM_COL32_WHITE : IM_COL32(215, 215, 215, 255));

    // class mark + tier, upper left
    const Texture& cls = classIcon(ctx, v.cls, premiumStyle);
    imageFit(dl, cls, ImVec2(cx - 44 * u, cy - 16 * u), 16 * u, 16 * u);
    text(dl, ctx.fonts.title, 15 * u, ImVec2(cx - 34 * u, cy - 24 * u), premiumStyle ? kGold : kTierColor, romanTier(v.tier));
    // name, right of the image
    std::string name = g.displayName(v.id);
    text(dl, ctx.fonts.bold, 14 * u, ImVec2(cx + 7 * u, cy + 1 * u), hovered ? IM_COL32(255, 255, 255, 255) : (premiumStyle ? IM_COL32(255, 228, 192, 255) : kNameColor), name);

    if (hovered) {
        ImGui::BeginTooltip();
        ImGui::PushFont(ctx.fonts.bold, 16);
        ImGui::TextUnformatted(g.displayName(v.id, false).c_str());
        ImGui::PopFont();
        ImGui::TextDisabled(tr("Tier %s  -  %s"), romanTier(v.tier), className(v.cls));
        ImGui::Separator();
        ImGui::TextUnformatted(tr("Click to view the armor"));
        ImGui::EndTooltip();
    }
    return clicked;
}

std::string TreeView::drawTree(Context& ctx, float x0, float x1, float top, float bottom, float hoverBottom) {
    Game& g = *ctx.game;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string& nation = g.nations[nation_];
    const wot::TreeLayout& t = g.trees[nation].research;

    columns_ = std::max(t.columns, 11);
    viewWidth_ = x1 - x0;
    // Like the game: the tier columns share the available width, each at least 160 rem wide
    // (rem = window height / 1080), so all 11 tiers fit whenever the window is wide enough.
    const float rem = ImGui::GetIO().DisplaySize.y / 1080.0f;
    columnWidth_ = std::max(160 * rem, viewWidth_ / columns_);
    float maxScroll = std::max(0.0f, columns_ * columnWidth_ - viewWidth_);
    float& target = scrollTarget_[nation];
    float& scroll = scroll_[nation];

    // input: wheel and drag scroll the tree horizontally
    bool overTree = ImGui::IsWindowHovered() && io.MousePos.x > x0 - 20 && io.MousePos.y > top && io.MousePos.y < hoverBottom;
    if (overTree && io.MouseWheel != 0) target -= io.MouseWheel * columnWidth_ * 0.5f;
    if (overTree && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) dragging_ = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) dragging_ = false;
    if (dragging_) target -= io.MouseDelta.x;
    target = std::clamp(target, 0.0f, maxScroll);
    scroll += (target - scroll) * std::min(1.0f, io.DeltaTime * 14);
    if (std::fabs(target - scroll) < 0.5f) scroll = target;

    drawRuler(ctx, x0, x1, top + 26);

    float y0 = top + 96, y1 = bottom - 14;
    int rows = std::max(1, t.rows);
    float rowH = (y1 - y0) / rows;
    auto center = [&](const wot::TreeNode& n) {
        return ImVec2(x0 + (n.column - 0.5f) * columnWidth_ - scroll, y0 + (n.row - 0.5f) * rowH);
    };

    dl->PushClipRect(ImVec2(x0 - 16, top + 50), ImVec2(x1, bottom), true);
    ImGui::PushClipRect(ImVec2(x0 - 16, top + 50), ImVec2(x1, hoverBottom), true);  // also limits hover hit-tests
    // lines first, behind the nodes
    for (auto& n : t.nodes) {
        ImVec2 p = center(n);
        for (auto& childId : n.lines) {
            const wot::TreeNode* ch = t.find(childId);
            if (!ch) continue;
            ImVec2 c = center(*ch);
            if (std::fabs(c.y - p.y) < 1) {
                dl->AddLine(p, c, kLineColor, 1.5f);
                continue;
            }
            float dir = c.y > p.y ? 1.0f : -1.0f;
            float r = std::min({10.0f, std::fabs(c.y - p.y) / 2, std::max(1.0f, (c.x - p.x) / 2)});
            dl->PathLineTo(p);
            dl->PathLineTo(ImVec2(p.x, c.y - dir * r));
            if (dir > 0) dl->PathArcTo(ImVec2(p.x + r, c.y - r), r, kPi, kPi / 2, 8);
            else dl->PathArcTo(ImVec2(p.x + r, c.y + r), r, kPi, kPi * 1.5f, 8);
            dl->PathLineTo(c);
            dl->PathStroke(kLineColor, 0, 1.5f);
        }
    }
    std::string clicked;
    for (auto& n : t.nodes) {
        const wot::VehicleInfo* v = g.info(n.id);
        if (!v) continue;
        ImVec2 c = center(n);
        if (c.x < x0 - 120 || c.x > x1 + 120) continue;
        if (drawNode(ctx, *v, c.x, c.y, rowH, false)) clicked = n.id;
    }
    ImGui::PopClipRect();
    dl->PopClipRect();
    return clicked;
}

std::string TreeView::drawStrip(Context& ctx, float x0, float x1, float top, float bottom) {
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetIO().DisplaySize.x;
    const std::string& nation = g.nations[nation_];
    const NationExtras& ex = extras(ctx, nation);
    float scroll = scroll_[nation];

    imageCover(dl, ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/premium_background.png"), ImVec2(0, top), ImVec2(W, bottom));
    dl->AddRectFilledMultiColor(ImVec2(0, top), ImVec2(W, bottom), IM_COL32(60, 40, 10, 90), IM_COL32(60, 40, 10, 90),
                                IM_COL32(20, 14, 6, 200), IM_COL32(20, 14, 6, 200));
    dl->AddLine(ImVec2(0, top), ImVec2(W, top), IM_COL32(200, 150, 70, 200));

    float premTop = top + 12, otherTop = premTop + kStripRowH + 12;
    dl->AddLine(ImVec2(kSidebarX, otherTop - 6), ImVec2(W - 20, otherTop - 6), IM_COL32(200, 150, 70, 70));
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, premTop + 4), kGold, tr("PREMIUM"));
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, otherTop + 4), IM_COL32(200, 190, 170, 255), tr("OTHER"));

    std::string clicked;
    dl->PushClipRect(ImVec2(x0 - 20, top), ImVec2(x1, bottom), true);
    // One vehicle per tier cell; "+N more" below its name opens the tier's full list.
    auto row = [&](const std::map<int, std::vector<StripItem>>& byTier, float rowTop, bool premium) {
        for (auto& kv : byTier) {
            float colX = x0 + (kv.first - 1) * columnWidth_ - scroll;
            if (colX > x1 || colX + columnWidth_ < x0 - 20) continue;
            const auto& items = kv.second;
            const wot::VehicleInfo* v = items.empty() ? nullptr : g.info(items[0].id);
            if (!v) continue;
            ImVec2 a(colX + 6, rowTop), b(colX + columnWidth_ - 6, rowTop + 26);
            ImGui::SetCursorScreenPos(a);
            ImGui::PushID(v->id.c_str());
            bool hit = ImGui::InvisibleButton("##strip", ImVec2(b.x - a.x, b.y - a.y));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (hov) dl->AddRectFilled(a, b, IM_COL32(255, 210, 140, 40), 4);
            imageFit(dl, classIcon(ctx, v->cls, premium), ImVec2(a.x + 9, a.y + 13), 16, 16);
            imageFit(dl, ctx.textures.first(*g.pkgs, {vehicleIconPath(*v), vehicleIconFallback(*v)}), ImVec2(a.x + 42, a.y + 12), 54, 43);
            text(dl, ctx.fonts.bold, 13, ImVec2(a.x + 66, a.y + 5), hov ? IM_COL32_WHITE : (premium ? kGold : kNameColor),
                 g.displayName(v->id));
            if (hov) {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted(g.displayName(v->id, false).c_str());
                ImGui::TextDisabled(tr("Tier %s  -  %s"), romanTier(v->tier), className(v->cls));
                ImGui::EndTooltip();
            }
            if (hit) clicked = v->id;

            if (items.size() > 1) {
                char label[48];
                snprintf(label, sizeof label, tr("+%d more"), (int)items.size() - 1);
                ImVec2 ls = textSize(ctx.fonts.bold, 12, label);
                ImVec2 m(a.x + 66, rowTop + 24);
                ImGui::SetCursorScreenPos(m);
                ImGui::PushID(premium ? 1000 + kv.first : 2000 + kv.first);
                if (ImGui::InvisibleButton("##more", ImVec2(ls.x + 4, ls.y + 2))) ImGui::OpenPopup("list");
                bool mh = ImGui::IsItemHovered();
                text(dl, ctx.fonts.bold, 12, m, mh ? IM_COL32_WHITE : IM_COL32(200, 190, 170, 220), label);
                if (ImGui::BeginPopup("list")) {
                    stripPopupOpen_ = true;
                    ImGui::TextDisabled(tr("Tier %s - %s"), romanTier(kv.first), premium ? tr("premium vehicles") : tr("other vehicles"));
                    ImGui::Separator();
                    for (auto& it : items)
                        if (ImGui::Selectable((g.displayName(it.id, false) + "##" + it.id).c_str())) clicked = it.id;
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }
    };
    row(ex.premium, premTop, true);
    row(ex.other, otherTop, false);
    dl->PopClipRect();
    return clicked;
}


// ---------------------------------------------------------------- premium / other panel
// Like the game's PremiumVehicles block: collapsed it is the strip below the tree; on hover it
// slides up (0.6 s ease-in-out), fades in the header and shows every vehicle in its tier column,
// 92-unit rows. Here it also has a second section with the nation's other vehicles.

namespace {
constexpr float kPanelPitchRem = 92;  // row pitch of the expanded panel: the game's --vehicleHeight
constexpr float kPanelHeaderH = 80;   // header: 32 rem padding + 48 rem margin
constexpr float kOtherHeaderH = 40;
float easeInOut(float t) { return t < 0.5f ? 2 * t * t : 1 - (-2 * t + 2) * (-2 * t + 2) / 2; }
}  // namespace

std::string TreeView::drawPanel(Context& ctx, float x0, float x1, float collapsedTop, float bottom) {
    const float kPanelPitch = kPanelPitchRem * ImGui::GetIO().DisplaySize.y / 1080.0f;
    Game& g = *ctx.game;
    ImGuiIO& io = ImGui::GetIO();
    const std::string& nation = g.nations[nation_];
    const NationExtras& ex = extras(ctx, nation);
    if (panelNation_ != nation) { panelNation_ = nation; panelScroll_ = 0; }

    float collapsedH = bottom - collapsedTop;
    int premRows = std::max(1, ex.maxPremium), otherRows = std::max(1, ex.maxOther);
    float contentH = kPanelHeaderH + premRows * kPanelPitch + kOtherHeaderH + otherRows * kPanelPitch + 16;
    float maxH = bottom - kTopBar - 110;  // keep the tier ruler and the nation name visible
    float expandedH = std::max(collapsedH, std::min(contentH, maxH));

    // open while the mouse is over the panel (or one of its popups is open)
    bool over = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByPopup) && io.MousePos.y >= panelTop_ &&
                io.MousePos.y <= bottom && io.MousePos.x >= 0;
    bool keepOpen = stripPopupOpen_;  // one of the strip's own "+N more" lists (last frame)
    stripPopupOpen_ = false;
    panelT_ = std::clamp(panelT_ + (over || keepOpen ? 1 : -1) * io.DeltaTime / 0.6f, 0.0f, 1.0f);
    float e = easeInOut(panelT_);
    float panelH = collapsedH + (expandedH - collapsedH) * e;
    float top = bottom - panelH;
    panelTop_ = top;
    if (panelT_ <= 0) panelScroll_ = 0;

    if (e < 0.01f) return drawStrip(ctx, x0, x1, collapsedTop, bottom);

    // scroll the expanded panel with the wheel (the tree ignores the wheel while the panel covers it)
    float maxScroll = std::max(0.0f, contentH - expandedH);
    if (over && io.MouseWheel != 0) panelScroll_ = std::clamp(panelScroll_ - io.MouseWheel * kPanelPitch * 0.75f, 0.0f, maxScroll);
    panelScroll_ = std::min(panelScroll_, maxScroll);
    return drawExpanded(ctx, x0, x1, top, bottom, e);
}

std::string TreeView::drawExpanded(Context& ctx, float x0, float x1, float top, float bottom, float e) {
    const float kPanelPitch = kPanelPitchRem * ImGui::GetIO().DisplaySize.y / 1080.0f;
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float W = ImGui::GetIO().DisplaySize.x;
    const std::string& nation = g.nations[nation_];
    const NationExtras& ex = extras(ctx, nation);
    float scroll = scroll_[nation];
    int alpha = (int)(255 * e);

    // background, header (laurel emblem) and glow, as in the game
    dl->AddRectFilled(ImVec2(0, top), ImVec2(W, bottom), IM_COL32(46, 35, 18, 255));
    imageCover(dl, ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/premium_background.png"), ImVec2(0, top), ImVec2(W, bottom));
    // Sizes from the game's CSS, in rem (window height / 1080) like the flags:
    // header 1920x269 rem at top -9 rem, 11 rem right of center; glow 1920x720 rem centered on the header;
    // title 16 rem, 32 rem below the top.
    const float rem = ImGui::GetIO().DisplaySize.y / 1080.0f;
    const float hx = W / 2 + 11 * rem, hy = top - 9 * rem;
    const Texture& glow = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/premium_glow.png");
    if (glow.valid())
        dl->AddImage(glow.id(), ImVec2(hx - 960 * rem, hy + 134.5f * rem - 360 * rem), ImVec2(hx + 960 * rem, hy + 134.5f * rem + 360 * rem),
                     ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, alpha));
    const Texture& header = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/premium_header.png");
    if (header.valid())
        dl->AddImage(header.id(), ImVec2(hx - 960 * rem, hy), ImVec2(hx + 960 * rem, hy + 269 * rem), ImVec2(0, 0), ImVec2(1, 1),
                     IM_COL32(255, 255, 255, alpha));
    dl->AddLine(ImVec2(0, top), ImVec2(W, top), IM_COL32(200, 150, 70, (int)(200 * (1 - e) + 60 * e)));
    const char* title = tr("PREMIUM VEHICLES");
    const float titleSize = 16 * rem;
    ImVec2 ts = textSize(ctx.fonts.bold, titleSize, title);
    text(dl, ctx.fonts.bold, titleSize, ImVec2(hx - ts.x / 2, top + 32 * rem), IM_COL32(255, 232, 168, alpha), title);

    std::string clicked;
    float contentTop = top + kPanelHeaderH - panelScroll_;
    int premRows = std::max(1, ex.maxPremium);
    float otherTop = contentTop + premRows * kPanelPitch + kOtherHeaderH;

    // clip everything below the header line; hover hit-tests are clipped the same way
    ImVec2 clipA(0, top + kPanelHeaderH - 34), clipB(W, bottom);
    dl->PushClipRect(clipA, clipB, true);
    ImGui::PushClipRect(clipA, clipB, true);

    // the game's dotted column background
    for (int c = 1; c <= columns_; ++c) {
        float cx0 = x0 + (c - 1) * columnWidth_ - scroll;
        if (cx0 > x1 || cx0 + columnWidth_ < x0) continue;
        for (float y = contentTop - kPanelPitch / 2; y < bottom; y += 18.4f)
            for (float x = cx0 + 8; x < cx0 + columnWidth_; x += 16)
                if (y > clipA.y) dl->AddRectFilled(ImVec2(x, y), ImVec2(x + 2, y + 2), IM_COL32(219, 163, 88, (int)(30 * e)));
    }

    // "OTHER VEHICLES" section label
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, otherTop - kOtherHeaderH + 10), IM_COL32(220, 205, 175, alpha), tr("OTHER VEHICLES"));
    dl->AddLine(ImVec2(kSidebarX, otherTop - 12), ImVec2(W - 20, otherTop - 12), IM_COL32(200, 150, 70, (int)(70 * e)));
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, contentTop + 10), IM_COL32(255, 228, 192, alpha), tr("PREMIUM"));

    // vehicles: full tree nodes, one column per tier
    ImGui::PushClipRect(ImVec2(x0 - 20, clipA.y), ImVec2(x1, bottom), true);
    auto section = [&](const std::map<int, std::vector<StripItem>>& byTier, float sectionTop, bool premium) {
        for (auto& kv : byTier) {
            float cx = x0 + (kv.first - 0.5f) * columnWidth_ - scroll;
            if (cx < x0 - 120 || cx > x1 + 120) continue;
            for (size_t k = 0; k < kv.second.size(); ++k) {
                float cy = sectionTop + (k + 0.5f) * kPanelPitch;
                if (cy < clipA.y - kPanelPitch || cy > bottom + kPanelPitch) continue;
                const wot::VehicleInfo* v = g.info(kv.second[k].id);
                if (v && drawNode(ctx, *v, cx, cy, kPanelPitch, premium)) clicked = v->id;
            }
        }
    };
    section(ex.premium, contentTop, true);
    section(ex.other, otherTop, false);
    ImGui::PopClipRect();

    ImGui::PopClipRect();
    dl->PopClipRect();
    return clicked;
}

}  // namespace app
