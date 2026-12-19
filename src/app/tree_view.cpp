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
constexpr float kItemH = 30;      // strip item height
constexpr int kPremiumCap = 3;    // strip items shown per tier before "+N"
constexpr int kOtherCap = 2;

const ImU32 kLineColor = IM_COL32(118, 123, 130, 170);
const ImU32 kNameColor = IM_COL32(178, 182, 188, 255);
const ImU32 kTierColor = IM_COL32(150, 154, 160, 255);
const ImU32 kGold = IM_COL32(232, 190, 110, 255);

std::string lower(std::string s) {
    for (char& c : s) c = (char)tolower((unsigned char)c);
    return s;
}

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
    int premRows = std::max(1, std::min(kPremiumCap, ex.maxPremium));
    int otherRows = std::max(1, std::min(kOtherCap, ex.maxOther));
    float stripH = 14 + premRows * kItemH + 14 + otherRows * kItemH + 10;
    float stripTop = H - stripH;

    std::string clicked;
    std::string c = drawTopBar(ctx);
    if (!c.empty()) clicked = c;
    drawSidebar(ctx, kTopBar, stripTop);
    c = drawTree(ctx, kTreeX0, W - 34, kTopBar, stripTop);
    if (!c.empty()) clicked = c;
    c = drawStrip(ctx, kTreeX0, W - 34, stripTop, H);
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
    text(dl, ctx.fonts.bold, 15, ImVec2(x + 14, 13), IM_COL32(120, 124, 130, 255), "TECH TREE");

    // search
    std::string clicked;
    const float searchW = 260;
    ImGui::SetCursorPos(ImVec2(W - searchW - 60, 9));
    ImGui::SetNextItemWidth(searchW);
    ImGui::InputTextWithHint("##search", "Search vehicle", search_, sizeof search_);
    bool searchActive = ImGui::IsItemActive();
    ImVec2 under(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 2);
    ImGui::SameLine();
    if (ImGui::Button("Settings")) settingsRequested = true;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Game folder");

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
        ImGui::SetNextWindowSize(ImVec2(searchW + 70, 0));
        ImGui::Begin("##searchresults", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoFocusOnAppearing);
        if (hits.empty()) ImGui::TextDisabled("No vehicles found");
        for (auto& h : hits) {
            ImGui::PushID(h.id.c_str());
            const Texture& flag = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/nations/" + h.nation + ".png");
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
        if (!searchActive && ImGui::IsKeyPressed(ImGuiKey_Escape)) search_[0] = 0;
    }
    return clicked;
}

void TreeView::drawSidebar(Context& ctx, float top, float bottom) {
    Game& g = *ctx.game;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string& nation = g.nations[nation_];
    std::string title = g.nationName(nation);
    for (char& c : title) c = (char)toupper((unsigned char)c);
    text(dl, ctx.fonts.title, 30, ImVec2(kSidebarX, top + 62), IM_COL32(235, 236, 238, 255), title);

    float y0 = top + 106;
    float step = std::min(48.0f, (bottom - 8 - y0) / std::max<size_t>(1, g.nations.size()));
    float fw = std::min(60.0f, step / 46 * 66), fh = fw * 46 / 66;
    for (size_t i = 0; i < g.nations.size(); ++i) {
        ImVec2 a(kSidebarX + 2, y0 + i * step), b(a.x + fw, a.y + fh);
        bool selected = (int)i == nation_;
        ImGui::SetCursorScreenPos(a);
        ImGui::PushID((int)i);
        bool clicked = ImGui::InvisibleButton("##flag", ImVec2(fw, fh));
        bool hovered = ImGui::IsItemHovered();
        ImGui::PopID();
        if (selected) {  // orange glow from the left edge, like the game's selected nation
            ImU32 hot = IM_COL32(235, 95, 40, 150), none = IM_COL32(235, 95, 40, 0);
            dl->AddRectFilledMultiColor(ImVec2(0, a.y - 4), ImVec2(b.x + 34, b.y + 4), hot, none, none, hot);
            dl->AddRectFilled(ImVec2(0, a.y - 4), ImVec2(3, b.y + 4), IM_COL32(255, 140, 70, 220));
        }
        const Texture& flag = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/nations/" + g.nations[i] + ".png");
        ImU32 tint = selected || hovered ? IM_COL32_WHITE : IM_COL32(190, 190, 190, 235);
        imageFit(dl, flag, ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2), fw, fh, tint);
        if (selected) text(dl, ctx.fonts.bold, 16, ImVec2(b.x + 6, a.y + fh / 2 - 9), kGold, ">");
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
            ImVec2 ns = textSize(ctx.fonts.bold, 12, "NEW TIER");
            text(dl, ctx.fonts.bold, 12, ImVec2(cx - ns.x / 2, y + 22), IM_COL32(220, 222, 226, 255), "NEW TIER");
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
    const float imgW = 80, imgH = 64;  // the x120x96 render at 2/3 size, like the game's nodes
    float half = std::min(30.0f, rowH / 2 - 1);  // never taller than the row: one node hovered at a time
    ImVec2 hitA(cx - 50, cy - half), hitB(cx + 90, cy + half);
    ImGui::SetCursorScreenPos(hitA);
    ImGui::PushID(v.id.c_str());
    bool clicked = ImGui::InvisibleButton("##node", ImVec2(hitB.x - hitA.x, hitB.y - hitA.y));
    bool hovered = ImGui::IsItemHovered();
    ImGui::PopID();
    if (hovered) hovered_ = v.id;

    ImVec2 imgC(cx, cy - 2);
    if (hovered) {
        // The game's dotted hover floor in the node box, faded by the game's radial mask (tech tree CSS).
        // Box measured against a game screenshot (1920 px): 110 x 88, centered 10 px right of the tank.
        const Texture& floor = ctx.textures.get(*g.pkgs, premiumStyle ? "gui/maps/icons/tech_tree/vehicle_hover_premium.png"
                                                                      : "gui/maps/icons/tech_tree/vehicle_hover.png");
        imageRadialMask(dl, floor, ImVec2(imgC.x + 10, imgC.y - 1), 110, 88);
    }
    if (v.id == highlight_ && ImGui::GetTime() < highlightUntil_) {
        float a = 0.5f + 0.5f * std::sin((float)ImGui::GetTime() * 8);
        dl->AddRect(hitA, hitB, IM_COL32(255, 200, 110, (int)(120 + 120 * a)), 6.0f, 2.0f);
    }
    const Texture& icon = ctx.textures.first(*g.pkgs, {vehicleIconPath(v), vehicleIconFallback(v)});
    imageFit(dl, icon, imgC, imgW, imgH, hovered ? IM_COL32_WHITE : IM_COL32(215, 215, 215, 255));

    // class mark + tier, upper left
    const Texture& cls = ctx.textures.get(*g.pkgs, classIconPath(v.cls, premiumStyle));
    imageFit(dl, cls, ImVec2(cx - 44, cy - 16), 16, 16);
    text(dl, ctx.fonts.title, 15, ImVec2(cx - 34, cy - 24), premiumStyle ? kGold : kTierColor, romanTier(v.tier));
    // name, right of the image
    std::string name = g.displayName(v.id);
    text(dl, ctx.fonts.bold, 14, ImVec2(cx + 7, cy + 1), hovered ? IM_COL32(255, 255, 255, 255) : (premiumStyle ? kGold : kNameColor), name);

    if (hovered) {
        ImGui::BeginTooltip();
        ImGui::PushFont(ctx.fonts.bold, 16);
        ImGui::TextUnformatted(g.displayName(v.id, false).c_str());
        ImGui::PopFont();
        ImGui::TextDisabled("Tier %s  -  %s", romanTier(v.tier), className(v.cls));
        ImGui::TextDisabled("%s", v.id.c_str());
        ImGui::Separator();
        ImGui::TextUnformatted("Click to view the armor");
        ImGui::EndTooltip();
    }
    return clicked;
}

std::string TreeView::drawTree(Context& ctx, float x0, float x1, float top, float bottom) {
    Game& g = *ctx.game;
    ImGuiIO& io = ImGui::GetIO();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const std::string& nation = g.nations[nation_];
    const wot::TreeLayout& t = g.trees[nation].research;

    columns_ = std::max(t.columns, 11);
    viewWidth_ = x1 - x0;
    columnWidth_ = 163;  // the game's column pitch: all 11 tiers fit a 1920 px window
    float maxScroll = std::max(0.0f, columns_ * columnWidth_ - viewWidth_);
    float& target = scrollTarget_[nation];
    float& scroll = scroll_[nation];

    // input: wheel and drag scroll the tree horizontally
    bool overTree = ImGui::IsWindowHovered() && io.MousePos.x > x0 - 20 && io.MousePos.y > top && io.MousePos.y < bottom;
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
    ImGui::PushClipRect(ImVec2(x0 - 16, top + 50), ImVec2(x1, bottom), true);  // also limits hover hit-tests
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

    int premRows = std::max(1, std::min(kPremiumCap, ex.maxPremium));
    float premTop = top + 12, otherTop = premTop + premRows * kItemH + 14;
    dl->AddLine(ImVec2(kSidebarX, otherTop - 7), ImVec2(W - 20, otherTop - 7), IM_COL32(200, 150, 70, 70));
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, premTop + 4), kGold, "PREMIUM");
    text(dl, ctx.fonts.title, 16, ImVec2(kSidebarX, otherTop + 4), IM_COL32(200, 190, 170, 255), "OTHER");

    std::string clicked;
    dl->PushClipRect(ImVec2(x0 - 20, top), ImVec2(x1, bottom), true);
    auto row = [&](const std::map<int, std::vector<StripItem>>& byTier, float rowTop, int cap, bool premium) {
        for (auto& kv : byTier) {
            float colX = x0 + (kv.first - 1) * columnWidth_ - scroll;
            if (colX > x1 || colX + columnWidth_ < x0 - 20) continue;
            const auto& items = kv.second;
            int shown = (int)items.size() > cap ? cap - 1 : (int)items.size();
            for (int i = 0; i < shown; ++i) {
                const wot::VehicleInfo* v = g.info(items[i].id);
                if (!v) continue;
                ImVec2 a(colX + 6, rowTop + i * kItemH), b(colX + columnWidth_ - 6, a.y + kItemH - 2);
                ImGui::SetCursorScreenPos(a);
                ImGui::PushID(v->id.c_str());
                bool hit = ImGui::InvisibleButton("##strip", ImVec2(b.x - a.x, b.y - a.y));
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hov) dl->AddRectFilled(a, b, IM_COL32(255, 210, 140, 40), 4);
                imageFit(dl, ctx.textures.get(*g.pkgs, classIconPath(v->cls, premium)), ImVec2(a.x + 9, a.y + 14), 16, 16);
                imageFit(dl, ctx.textures.first(*g.pkgs, {vehicleIconPath(*v), vehicleIconFallback(*v)}), ImVec2(a.x + 42, a.y + 13), 54, 43);  // a bit smaller than tree nodes: strip rows are stacked
                text(dl, ctx.fonts.bold, 13, ImVec2(a.x + 66, a.y + 7), hov ? IM_COL32_WHITE : (premium ? kGold : kNameColor),
                     g.displayName(v->id));
                if (hov) {
                    ImGui::BeginTooltip();
                    ImGui::TextUnformatted(g.displayName(v->id, false).c_str());
                    ImGui::TextDisabled("Tier %s  -  %s  -  %s", romanTier(v->tier), className(v->cls), v->id.c_str());
                    ImGui::EndTooltip();
                }
                if (hit) clicked = v->id;
            }
            if ((int)items.size() > shown) {
                ImVec2 a(colX + 6, rowTop + shown * kItemH);
                ImGui::SetCursorScreenPos(a);
                std::string popupId = std::string(premium ? "##morep" : "##moreo") + std::to_string(kv.first);
                char label[48];
                snprintf(label, sizeof label, "+%d more", (int)items.size() - shown);
                ImGui::PushID(popupId.c_str());
                if (ImGui::InvisibleButton("##more", ImVec2(columnWidth_ - 12, kItemH - 2))) ImGui::OpenPopup("list");
                bool hov = ImGui::IsItemHovered();
                text(dl, ctx.fonts.bold, 13, ImVec2(a.x + 10, a.y + 7), hov ? IM_COL32_WHITE : IM_COL32(200, 190, 170, 255), label);
                if (ImGui::BeginPopup("list")) {
                    ImGui::TextDisabled("Tier %s - %s", romanTier(kv.first), premium ? "premium" : "other vehicles");
                    ImGui::Separator();
                    for (auto& it : items)
                        if (ImGui::Selectable((g.displayName(it.id, false) + "##" + it.id).c_str())) clicked = it.id;
                    ImGui::EndPopup();
                }
                ImGui::PopID();
            }
        }
    };
    row(ex.premium, premTop, kPremiumCap, true);
    row(ex.other, otherTop, kOtherCap, false);
    dl->PopClipRect();
    return clicked;
}

}  // namespace app
