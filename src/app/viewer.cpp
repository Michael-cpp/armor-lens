#include "viewer.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <stdexcept>
#include <thread>

#include "imgui.h"
#include "shaders.h"
#include "sokol_glue.h"

namespace app {

using V3 = Viewer::V3;

namespace {

const char* kParts[4] = {"Chassis", "Hull", "Turret", "Gun"};
const float kModuleColor[3] = {0.29f, 0.64f, 0.87f};
const float kZeroColor[3] = {0.42f, 0.48f, 0.55f};
const float kDimColor[3] = {0.30f, 0.31f, 0.34f};
constexpr float kTopBar = 64;  // the overlay header's height (no background)

V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 scale(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 normalize(V3 a) { float l = std::sqrt(dot(a, a)); return l > 0 ? scale(a, 1 / l) : a; }

void gradient(float x, float out[3]) {  // green -> yellow -> red -> purple
    static const float stops[4][3] = {{0.20f, 0.75f, 0.30f}, {0.95f, 0.85f, 0.20f}, {0.90f, 0.25f, 0.15f}, {0.55f, 0.10f, 0.45f}};
    x = std::clamp(x, 0.0f, 1.0f) * 3;
    int i = std::min(2, (int)x);
    float k = x - i;
    for (int j = 0; j < 3; ++j) out[j] = stops[i][j] + (stops[i + 1][j] - stops[i][j]) * k;
}

ImU32 toImColor(const float c[3]) { return IM_COL32((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255), 255); }

int partIndex(const std::string& p) {
    for (int i = 0; i < 4; ++i)
        if (p == kParts[i]) return i;
    return 0;
}

void mul(const float* a, const float* b, float* out) {  // column-major out = a * b
    float r[16];
    for (int c = 0; c < 4; ++c)
        for (int ri = 0; ri < 4; ++ri) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + ri] * b[c * 4 + k];
            r[c * 4 + ri] = s;
        }
    memcpy(out, r, sizeof r);
}

// The in-game module name ("#domain:key" translated), or the definition's name if it has none.
std::string moduleName(wot::Localizer& text, const wot::Component& c) {
    std::string s = c.userString.empty() ? "" : text.get(c.userString);
    return s.empty() ? c.name : s;
}

std::string lowerCase(const std::string& s) { return lowerUtf8(s); }

bool isTechnicalEntry(const std::string& id) {  // as in the tech tree: bots, dummies, training maps
    static const char* markers[] = {"MapsTraining", "Dummy", "_bot", "Bot_", "Pillbox", "Bomber", "Env_"};
    for (auto m : markers)
        if (id.find(m) != std::string::npos) return true;
    return false;
}

// penetration results (legend keys in penetration mode)
enum PenKey { kPenYes, kPenMaybe, kPenNo, kPenRicochet, kPenNoDamage, kPenNone };
const float kRicochetColor[3] = {0.49f, 0.44f, 0.82f};
const float kNoDamageColor[3] = {0.47f, 0.51f, 0.55f};

// A shell, standing, `h` px tall with its top at `top`; the nose's shape tells the type apart:
// AP a pointed ogive, APCR a thin dart in a wide sabot, HEAT a flat cone with a probe, HE a round
// nose with a band.
void drawShell(ImDrawList* dl, ImVec2 top, float h, wot::ShellKind kind, ImU32 color) {
    const float w = h * 0.30f, cx = top.x, y0 = top.y, yEnd = y0 + h;
    const float pi = 3.14159265f;
    ImU32 dark = (color & 0x00FFFFFF) | ((ImU32)(((color >> IM_COL32_A_SHIFT) & 0xFF) * 0.55f) << IM_COL32_A_SHIFT);
    auto nose = [&](float yBody, float yTip, float tipHalf, int shape) {  // shape: 0 ogive, 1 round, 2 cone
        std::vector<ImVec2> pts;
        const int n = 12;
        for (int i = 0; i <= n; ++i) {  // left side, body -> tip
            float t = (float)i / n, half;
            if (shape == 0) half = w / 2 * std::cos(t * pi / 2);
            else if (shape == 1) half = w / 2 * std::sqrt(std::max(0.0f, 1 - t * t));
            else half = w / 2 + (tipHalf - w / 2) * t;
            pts.push_back(ImVec2(cx - half, yBody + (yTip - yBody) * t));
        }
        for (int i = n; i >= 0; --i) pts.push_back(ImVec2(2 * cx - pts[i].x, pts[i].y));
        dl->AddConvexPolyFilled(pts.data(), (int)pts.size(), color);
    };
    const float rimTop = yEnd - h * 0.07f;
    switch (kind) {
    case wot::ShellKind::AP: {
        float yb = y0 + h * 0.40f;
        nose(yb, y0, 0, 0);
        dl->AddRectFilled(ImVec2(cx - w / 2, yb - 0.5f), ImVec2(cx + w / 2, rimTop), color);
        dl->AddRectFilled(ImVec2(cx - w * 0.56f, rimTop), ImVec2(cx + w * 0.56f, yEnd), color);
        break;
    }
    case wot::ShellKind::APCR: {
        // the penetrator: a thin dart over the whole length
        float dw = w * 0.42f, yb = y0 + h * 0.22f;
        ImVec2 tip[3] = {ImVec2(cx, y0), ImVec2(cx + dw / 2, yb), ImVec2(cx - dw / 2, yb)};
        dl->AddTriangleFilled(tip[0], tip[1], tip[2], color);
        dl->AddRectFilled(ImVec2(cx - dw / 2, yb - 0.5f), ImVec2(cx + dw / 2, rimTop), color);
        // the sabot: a wide cup around its lower half, set off by a gap
        float sTop = y0 + h * 0.52f;
        dl->AddRectFilled(ImVec2(cx - w / 2, sTop), ImVec2(cx + w / 2, rimTop), color);
        dl->AddLine(ImVec2(cx - dw / 2, sTop + 1), ImVec2(cx - dw / 2, rimTop - 1), dark, std::max(1.0f, h / 40));
        dl->AddLine(ImVec2(cx + dw / 2, sTop + 1), ImVec2(cx + dw / 2, rimTop - 1), dark, std::max(1.0f, h / 40));
        dl->AddRectFilled(ImVec2(cx - w * 0.56f, rimTop), ImVec2(cx + w * 0.56f, yEnd), color);
        break;
    }
    case wot::ShellKind::HEAT: {
        float yb = y0 + h * 0.46f, coneTop = y0 + h * 0.16f;
        nose(yb, coneTop, w * 0.14f, 2);
        dl->AddRectFilled(ImVec2(cx - w * 0.05f, y0), ImVec2(cx + w * 0.05f, coneTop + 1), color);  // the probe
        dl->AddRectFilled(ImVec2(cx - w / 2, yb - 0.5f), ImVec2(cx + w / 2, rimTop), color);
        dl->AddRectFilled(ImVec2(cx - w * 0.56f, rimTop), ImVec2(cx + w * 0.56f, yEnd), color);
        break;
    }
    case wot::ShellKind::HE: {
        float yb = y0 + h * 0.30f;
        nose(yb, y0 + h * 0.04f, 0, 1);
        dl->AddRectFilled(ImVec2(cx - w / 2, yb - 0.5f), ImVec2(cx + w / 2, rimTop), color);
        float band = y0 + h * 0.58f;
        dl->AddRectFilled(ImVec2(cx - w / 2, band), ImVec2(cx + w / 2, band + h * 0.05f), dark);
        dl->AddRectFilled(ImVec2(cx - w * 0.56f, rimTop), ImVec2(cx + w * 0.56f, yEnd), color);
        break;
    }
    }
}

// ------------------------------------------------------------------ panel widgets
// The right panel follows the game's armor inspector (vehicle hub): no box, a dark tint from the
// right edge, the UI kit's text palette, faint separators, UI-kit checkboxes and dropdowns.

const ImU32 kPrimary = IM_COL32(237, 230, 217, 255);    // --color-general-primary   #ede6d9
const ImU32 kSecondary = IM_COL32(178, 175, 171, 255);  // --color-general-secondary #b2afab
const ImU32 kTertiary = IM_COL32(142, 134, 125, 255);   // --color-general-tertiary  #8e867d
const ImU32 kSeparator = IM_COL32(196, 198, 192, 31);   // rgba(196, 198, 192, 0.12)

struct PanelUi {
    Context& ctx;
    float rem;  // window height / 1080, like the game's rem

    float width() const { return ImGui::GetContentRegionAvail().x; }

    void space(float h) { ImGui::Dummy(ImVec2(1, h * rem)); }

    // the panel's title bar: no background of its own (like the vehicle header), the title in the
    // game's bold font, upper case, and a separator line under it
    void titleBar(const char* t, float h) {
        ImVec2 wp(ImGui::GetWindowPos().x, ImGui::GetCursorScreenPos().y);  // the top, scrolled with the contents
        float ww = ImGui::GetWindowWidth(), fs = 18 * rem;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddLine(ImVec2(wp.x, wp.y + h), ImVec2(wp.x + ww, wp.y + h), IM_COL32(196, 198, 192, 46));
        std::string up(t);
        up = upperUtf8(up);
        ImVec2 ts = ctx.fonts.bold->CalcTextSizeA(fs, FLT_MAX, 0, up.c_str());
        dl->AddText(ctx.fonts.bold, fs, ImVec2(wp.x + 16 * rem, wp.y + (h - ts.y) / 2), kPrimary, up.c_str());
        ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, wp.y + h + 1));
        ImGui::Dummy(ImVec2(width(), 1));
        space(12);
    }

    // section title, like the inspector's "Armor" header
    void header(const char* t) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float fs = 18 * rem;
        ImGui::GetWindowDrawList()->AddText(ctx.fonts.ui, fs, p, IM_COL32(237, 230, 217, 230), t);
        ImGui::Dummy(ImVec2(width(), fs * 1.15f));
        space(4);
    }

    void separator() {
        space(10);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImGui::GetWindowDrawList()->AddLine(p, ImVec2(p.x + width(), p.y), kSeparator);
        ImGui::Dummy(ImVec2(width(), 1));
        space(10);
    }

    // checkbox like the settings screen's: a dark box, a light frame and tick; the label is
    // secondary, primary when checked or hovered
    bool checkbox(const char* label, bool* v) {
        float box = 18 * rem, fs = 17 * rem, h = std::max(box, fs * 1.3f);
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 ts = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, label);
        ImGui::PushID(label);
        bool clicked = ImGui::InvisibleButton("##cb", ImVec2(box + 8 * rem + ts.x, h));
        ImGui::PopID();
        bool hov = ImGui::IsItemHovered();
        if (clicked) *v = !*v;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 b0(p.x, p.y + (h - box) / 2), b1(b0.x + box, b0.y + box);
        dl->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, hov ? 130 : 110), 2 * rem);
        dl->AddRect(b0, b1, IM_COL32(237, 230, 217, hov ? 140 : 80), 2 * rem, 0, rem);
        if (*v) {
            ImVec2 pts[3] = {ImVec2(b0.x + box * 0.22f, b0.y + box * 0.52f), ImVec2(b0.x + box * 0.43f, b0.y + box * 0.72f),
                             ImVec2(b0.x + box * 0.78f, b0.y + box * 0.28f)};
            dl->AddPolyline(pts, 3, kPrimary, ImDrawFlags_None, 2 * rem);
        }
        dl->AddText(ctx.fonts.ui, fs, ImVec2(b1.x + 8 * rem, p.y + (h - ts.y) / 2), hov || *v ? kPrimary : kSecondary, label);
        space(4);
        return clicked;
    }

    // a dropdown in the inspector's style: caption on the left, a trigger with the selected
    // module's in-game name and the inspector's arrow; the list opens below it
    bool dropdown(const char* caption, int* index, const std::vector<wot::Component>& items) {
        float fs = 16 * rem, h = 34 * rem, capW = 64 * rem;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        ImVec2 cs = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, caption);
        dl->AddText(ctx.fonts.ui, fs, ImVec2(p.x, p.y + (h - cs.y) / 2), kTertiary, caption);
        ImGui::SetCursorScreenPos(ImVec2(p.x + capW, p.y));
        float w = width();
        ImGui::PushID(caption);
        bool clicked = ImGui::InvisibleButton("##trigger", ImVec2(w, h));
        bool hov = ImGui::IsItemHovered();
        bool open = ImGui::IsPopupOpen("##list");
        ImVec2 t0 = ImGui::GetItemRectMin(), t1 = ImGui::GetItemRectMax();
        dl->AddRectFilled(t0, t1, IM_COL32(237, 230, 217, hov || open ? 18 : 10), 2 * rem);
        dl->AddRect(t0, t1, IM_COL32(237, 230, 217, hov || open ? 90 : 45), 2 * rem);
        std::string cur = moduleName(ctx.game->text, items[*index]);
        float ax = t1.x - 10 * rem - 9 * rem;
        dl->PushClipRect(t0, ImVec2(ax - 6 * rem, t1.y), true);
        ImVec2 ls = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, cur.c_str());
        dl->AddText(ctx.fonts.ui, fs, ImVec2(t0.x + 10 * rem, t0.y + (h - ls.y) / 2), hov || open ? kPrimary : kSecondary, cur.c_str());
        dl->PopClipRect();
        // a chevron: down when closed, up when the list is open
        float cy = (t0.y + t1.y) / 2, aw = 9 * rem, ah = 4.5f * rem;
        float ya = open ? cy + ah / 2 : cy - ah / 2, yb = open ? cy - ah / 2 : cy + ah / 2;
        ImVec2 chev[3] = {ImVec2(ax, ya), ImVec2(ax + aw / 2, yb), ImVec2(ax + aw, ya)};
        dl->AddPolyline(chev, 3, hov || open ? kPrimary : kSecondary, ImDrawFlags_None, 1.5f * rem);
        if (clicked) ImGui::OpenPopup("##list");

        bool changed = false;
        ImGui::SetNextWindowPos(ImVec2(t0.x, t1.y + 2 * rem));
        ImGui::SetNextWindowSize(ImVec2(t1.x - t0.x, 0));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 5 * rem));
        ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 2 * rem);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(24, 26, 29, 246));
        ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(237, 230, 217, 40));
        if (ImGui::BeginPopup("##list")) {
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
            ImDrawList* pl = ImGui::GetWindowDrawList();
            float iw = ImGui::GetContentRegionAvail().x, ih = fs * 1.3f + 12 * rem;
            for (size_t i = 0; i < items.size(); ++i) {
                ImGui::PushID((int)i);
                std::string name = moduleName(ctx.game->text, items[i]);
                bool sel = *index == (int)i;
                if (ImGui::InvisibleButton("##item", ImVec2(iw, ih))) { *index = (int)i; changed = true; ImGui::CloseCurrentPopup(); }
                bool ih_ = ImGui::IsItemHovered();
                ImVec2 i0 = ImGui::GetItemRectMin(), i1 = ImGui::GetItemRectMax();
                if (ih_ || sel) pl->AddRectFilled(i0, i1, IM_COL32(237, 230, 217, ih_ ? 30 : 15));
                ImVec2 ns = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
                pl->AddText(ctx.fonts.ui, fs, ImVec2(i0.x + 12 * rem, i0.y + (ih - ns.y) / 2), ih_ ? kPrimary : sel ? kSecondary : kTertiary, name.c_str());
                ImGui::PopID();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
        ImGui::PopID();
        space(6);
        return changed;
    }

    // one legend row: swatch and thickness; returns true while the mouse is over it
    bool legendRow(const float c[3], const char* label) {
        float fs = 16 * rem, h = 25 * rem, sw = 14 * rem;
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x;
        ImGui::PushID(label);
        ImGui::InvisibleButton("##row", ImVec2(w, h));
        ImGui::PopID();
        bool hov = ImGui::IsItemHovered();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        if (hov) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), IM_COL32(237, 230, 217, 20), 2 * rem);
        dl->AddRectFilled(ImVec2(p.x + 6 * rem, p.y + (h - sw) / 2), ImVec2(p.x + 6 * rem + sw, p.y + (h + sw) / 2), toImColor(c), rem);
        ImVec2 ts = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, label);
        dl->AddText(ctx.fonts.ui, fs, ImVec2(p.x + 6 * rem + sw + 10 * rem, p.y + (h - ts.y) / 2), hov ? kPrimary : kSecondary, label);
        return hov;
    }

    // two-way switch across the panel ("Armor | Penetration"); returns true when it changes
    bool tabs(const char* a, const char* b, int* sel) {
        float fs = 16 * rem, h = 34 * rem, w = width();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool changed = false;
        const char* labels[2] = {a, b};
        for (int i = 0; i < 2; ++i) {
            ImVec2 t0(p.x + w / 2 * i, p.y), t1(p.x + w / 2 * (i + 1), p.y + h);
            ImGui::SetCursorScreenPos(t0);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##tab", ImVec2(w / 2, h)) && *sel != i) { *sel = i; changed = true; }
            ImGui::PopID();
            bool hov = ImGui::IsItemHovered(), on = *sel == i;
            dl->AddRectFilled(t0, t1, IM_COL32(237, 230, 217, on ? 34 : hov ? 16 : 6));
            if (on) dl->AddLine(ImVec2(t0.x, t1.y - 1), ImVec2(t1.x, t1.y - 1), kPrimary, 2 * rem);
            ImVec2 ts = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, labels[i]);
            dl->AddText(ctx.fonts.ui, fs, ImVec2((t0.x + t1.x - ts.x) / 2, t0.y + (h - ts.y) / 2), on || hov ? kPrimary : kTertiary, labels[i]);
        }
        dl->AddRect(p, ImVec2(p.x + w, p.y + h), IM_COL32(237, 230, 217, 40));
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
        ImGui::Dummy(ImVec2(w, 1));
        space(10);
        return changed;
    }

    // a button with the attacker: class mark, tier and name, "Change" on the right
    bool vehicleButton(const wot::VehicleInfo* info, const std::string& name) {
        float fs = 16 * rem, h = 40 * rem, w = width();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        bool clicked = ImGui::InvisibleButton("##attacker", ImVec2(w, h));
        bool hov = ImGui::IsItemHovered();
        ImVec2 t0 = ImGui::GetItemRectMin(), t1 = ImGui::GetItemRectMax();
        dl->AddRectFilled(t0, t1, IM_COL32(237, 230, 217, hov ? 18 : 10), 2 * rem);
        dl->AddRect(t0, t1, IM_COL32(237, 230, 217, hov ? 90 : 45), 2 * rem);
        float x = t0.x + 10 * rem, cy = (t0.y + t1.y) / 2;
        if (info) {
            drawClassMark(dl, ImVec2(x + 9 * rem, cy), 16 * rem, info->cls, kSecondary);
            x += 26 * rem;
            const char* tier = romanTier(info->tier);
            ImVec2 ts = ctx.fonts.bold->CalcTextSizeA(fs, FLT_MAX, 0, tier);
            dl->AddText(ctx.fonts.bold, fs, ImVec2(x, cy - ts.y / 2), kSecondary, tier);
            x += ts.x + 8 * rem;
        }
        const char* change = tr("Change");
        ImVec2 cs = ctx.fonts.ui->CalcTextSizeA(14 * rem, FLT_MAX, 0, change);
        float cx = t1.x - 10 * rem - cs.x;
        dl->AddText(ctx.fonts.ui, 14 * rem, ImVec2(cx, cy - cs.y / 2), hov ? kPrimary : kTertiary, change);
        dl->PushClipRect(ImVec2(x, t0.y), ImVec2(cx - 8 * rem, t1.y), true);
        ImVec2 ns = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
        dl->AddText(ctx.fonts.ui, fs, ImVec2(x, cy - ns.y / 2), kPrimary, name.c_str());
        dl->PopClipRect();
        space(8);
        return clicked;
    }

    // the gun's shells as cards: icon, type, penetration at the distance, damage
    bool shellCards(const std::vector<wot::Shell>& shells, int* sel, float distance) {
        if (shells.empty()) return false;
        float w = width(), gap = 6 * rem, h = 104 * rem;
        int n = (int)shells.size();
        float cw = (w - gap * (n - 1)) / n;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        bool changed = false;
        for (int i = 0; i < n; ++i) {
            const wot::Shell& s = shells[i];
            ImVec2 c0(p.x + i * (cw + gap), p.y), c1(c0.x + cw, c0.y + h);
            ImGui::SetCursorScreenPos(c0);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##shell", ImVec2(cw, h)) && *sel != i) { *sel = i; changed = true; }
            ImGui::PopID();
            bool hov = ImGui::IsItemHovered(), on = *sel == i;
            dl->AddRectFilled(c0, c1, IM_COL32(237, 230, 217, on ? 30 : hov ? 16 : 8), 2 * rem);
            dl->AddRect(c0, c1, on ? IM_COL32(237, 230, 217, 200) : IM_COL32(237, 230, 217, hov ? 90 : 40), 2 * rem, 0, on ? 1.5f * rem : 1);
            float icon = 40 * rem, cx = (c0.x + c1.x) / 2, y = c0.y + 6 * rem;
            ImU32 shellCol = s.premium ? IM_COL32(232, 190, 110, on || hov ? 255 : 210) : IM_COL32(214, 210, 202, on || hov ? 255 : 190);
            drawShell(dl, ImVec2(cx, y + 2 * rem), icon - 4 * rem, s.kind, shellCol);
            y += icon + 2 * rem;
            auto centered = [&](ImFont* f, float fs, ImU32 col, const char* txt) {
                ImVec2 ts = f->CalcTextSizeA(fs, FLT_MAX, 0, txt);
                dl->AddText(f, fs, ImVec2(cx - ts.x / 2, y), col, txt);
                y += ts.y;
            };
            centered(ctx.fonts.bold, 14 * rem, s.premium ? IM_COL32(232, 190, 110, 255) : kSecondary, tr(wot::shellKindName(s.kind)));
            char t1[32], t2[32];
            snprintf(t1, sizeof t1, tr("%.0f mm"), s.piercingAt(distance));
            snprintf(t2, sizeof t2, tr("%.0f HP"), s.damage);
            centered(ctx.fonts.ui, 16 * rem, on || hov ? kPrimary : kSecondary, t1);
            centered(ctx.fonts.ui, 13 * rem, kTertiary, t2);
            if (hov) {
                std::string name = s.userString.empty() ? "" : ctx.game->text.get(s.userString);
                ImGui::BeginTooltip();
                ImGui::PushFont(ctx.fonts.bold, 16);
                ImGui::TextUnformatted(name.empty() ? s.name.c_str() : name.c_str());
                ImGui::PopFont();
                ImGui::Text(tr("%s, %.0f mm caliber"), tr(wot::shellKindName(s.kind)), s.caliber);
                ImGui::Text(tr("Penetration %.0f mm at 100 m, %.0f mm at 500 m"), s.piercing[0], s.piercing[1]);
                if (s.ricochet < 90) ImGui::Text(tr("Ricochet from %.0f\xc2\xb0"), s.ricochet);
                if (s.normalization > 0) ImGui::Text(tr("Normalization %.0f\xc2\xb0"), s.normalization);
                ImGui::EndTooltip();
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
        ImGui::Dummy(ImVec2(w, 1));
        space(8);
        return changed;
    }

    // caption, a track with a handle, the value on the right
    bool slider(const char* caption, float* v, float lo, float hi, float step, const char* fmt) {
        float fs = 16 * rem, h = 30 * rem, capW = 64 * rem, valW = 56 * rem;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = width();
        ImVec2 cs = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, caption);
        dl->AddText(ctx.fonts.ui, fs, ImVec2(p.x, p.y + (h - cs.y) / 2), kTertiary, caption);
        float x0 = p.x + capW + 8 * rem, x1 = p.x + w - valW, cy = p.y + h / 2;
        ImGui::SetCursorScreenPos(ImVec2(x0 - 8 * rem, p.y));
        ImGui::PushID(caption);
        ImGui::InvisibleButton("##slider", ImVec2(x1 - x0 + 16 * rem, h));
        ImGui::PopID();
        bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
        bool changed = false;
        if (act) {
            float k = std::clamp((ImGui::GetIO().MousePos.x - x0) / (x1 - x0), 0.0f, 1.0f);
            float nv = std::round((lo + (hi - lo) * k) / step) * step;
            if (nv != *v) { *v = nv; changed = true; }
        }
        float k = (*v - lo) / (hi - lo);
        dl->AddLine(ImVec2(x0, cy), ImVec2(x1, cy), IM_COL32(237, 230, 217, 50), 2 * rem);
        dl->AddLine(ImVec2(x0, cy), ImVec2(x0 + (x1 - x0) * k, cy), IM_COL32(237, 230, 217, 170), 2 * rem);
        dl->AddCircleFilled(ImVec2(x0 + (x1 - x0) * k, cy), (hov || act ? 7 : 6) * rem, act ? kPrimary : IM_COL32(237, 230, 217, 220));
        char t[32];
        snprintf(t, sizeof t, fmt, *v);
        ImVec2 ts = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, t);
        dl->AddText(ctx.fonts.ui, fs, ImVec2(p.x + w - ts.x, p.y + (h - ts.y) / 2), kPrimary, t);
        ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + h));
        ImGui::Dummy(ImVec2(w, 1));
        space(6);
        return changed;
    }

    void note(const char* t, ImU32 col) {
        ImGui::PushFont(ctx.fonts.ui, 14 * rem);
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width());
        ImGui::TextUnformatted(t);
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
    }
};

}  // namespace

// ============================================================== setup

void Viewer::init() {
    sg_pipeline_desc pd = {};
    pd.shader = makeMeshShader();
    pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[2].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[3].format = SG_VERTEXFORMAT_FLOAT2;
    pd.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    pd.depth.write_enabled = true;
    pd.depth.bias = 1.0f;  // push faces back a little so edges stay visible
    pd.depth.bias_slope_scale = 1.0f;
    pd.cull_mode = SG_CULLMODE_NONE;
    pd.label = "mesh-pipeline";
    meshPip_ = sg_make_pipeline(&pd);

    sg_pipeline_desc ld = {};
    ld.shader = makeLineShader();
    ld.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    ld.primitive_type = SG_PRIMITIVETYPE_LINES;
    ld.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    ld.colors[0].blend.enabled = true;
    ld.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    ld.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ld.label = "edge-pipeline";
    linePip_ = sg_make_pipeline(&ld);
}

void Viewer::shutdown() {
    if (meshBuf_.id) sg_destroy_buffer(meshBuf_);
    if (lineBuf_.id) sg_destroy_buffer(lineBuf_);
}

std::string Viewer::open(Context& ctx, const std::string& id) {
    Game& g = *ctx.game;
    try {
        const wot::VehicleInfo* info = g.info(id);
        wot::Vehicle v = wot::loadVehicle(*g.pkgs, id, info ? info->nation : "");
        wot::MeshCache meshes;
        wot::loadVehicleMeshes(*g.pkgs, v, meshes);
        vehicle_ = std::move(v);
        meshes_ = std::move(meshes);
        id_ = id;
        chassis_ = (int)vehicle_.chassis.size() - 1;  // top modules
        turret_ = (int)vehicle_.turrets.size() - 1;
        gun_ = (int)vehicle_.turrets[turret_].guns.size() - 1;
        configure(true);
        if (attackerId_.empty()) setAttacker(ctx, id_);  // the vehicle shoots at itself until another is picked
        return "";
    } catch (const std::exception& e) {
        return e.what();
    }
}

// ============================================================== model -> gpu

void Viewer::recolor() {
    std::set<float> distinct;
    for (auto& g : groups_)
        if (g.thickness > 0) distinct.insert(g.thickness);
    distinct_.assign(distinct.begin(), distinct.end());
    groupColor_.resize(groups_.size() * 3);
    // legend entries: one per distinct thickness, then "0 mm", then "module"
    groupKey_.resize(groups_.size());
    for (size_t i = 0; i < groups_.size(); ++i) {
        float t = groups_[i].thickness;
        groupKey_[i] = t < 0 ? (int)distinct_.size() + 1
                     : t == 0 ? (int)distinct_.size()
                              : (int)(std::lower_bound(distinct_.begin(), distinct_.end(), t) - distinct_.begin());
    }
    for (size_t i = 0; i < groups_.size(); ++i) {
        float* c = &groupColor_[i * 3];
        const auto& g = groups_[i];
        if (highlightPrimary_ && !g.primary) { memcpy(c, kDimColor, sizeof kDimColor); continue; }
        if (g.thickness < 0) { memcpy(c, kModuleColor, sizeof kModuleColor); continue; }
        if (g.thickness == 0) { memcpy(c, kZeroColor, sizeof kZeroColor); continue; }
        // colored by rank: each distinct thickness gets its own step of the gradient
        size_t rank = std::lower_bound(distinct_.begin(), distinct_.end(), g.thickness) - distinct_.begin();
        gradient(distinct_.size() > 1 ? (float)rank / (distinct_.size() - 1) : 0, c);
    }
}

void Viewer::rebuildBuffers() {
    if (meshBuf_.id) sg_destroy_buffer(meshBuf_);
    if (lineBuf_.id) sg_destroy_buffer(lineBuf_);
    meshBuf_ = {};
    lineBuf_ = {};
    cpuVerts_.clear();
    cpuGroup_.clear();
    std::vector<float> lines;
    std::vector<wot::Vec3> gameVerts;  // for the shot tracer, in the game's own (left-handed) space
    for (size_t gi = 0; gi < groups_.size(); ++gi) {
        const auto& g = groups_[gi];
        if (!partVisible_[partIndex(g.part)]) continue;
        const float* c = &groupColor_[gi * 3];
        for (size_t i = 0; i + 2 < g.vertices.size(); i += 3) {
            // Game space is left-handed (x right, y up, z forward): mirror x for a right-handed view.
            V3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = {-g.vertices[i + k].x, g.vertices[i + k].y, g.vertices[i + k].z};
            for (int k = 0; k < 3; ++k) gameVerts.push_back(g.vertices[i + k]);
            V3 n = cross(sub(p[1], p[0]), sub(p[2], p[0]));
            for (int k = 0; k < 3; ++k) {
                cpuVerts_.push_back({{p[k].x, p[k].y, p[k].z}, {n.x, n.y, n.z}, {c[0], c[1], c[2]}, (float)gi, (float)groupKey_[gi]});
                V3 a = p[k], b = p[(k + 1) % 3];
                lines.insert(lines.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
            }
            cpuGroup_.push_back((int)gi);
        }
    }
    meshVerts_ = (int)cpuVerts_.size();
    lineVerts_ = (int)lines.size() / 3;
    bvh_.build(gameVerts);
    penDirty_ = true;
    if (mode_ == Mode::Penetration) updatePenetration();  // colors and uploads
    else uploadMesh();
    if (meshVerts_) {
        sg_buffer_desc l = {};
        l.data = {lines.data(), lines.size() * sizeof(float)};
        l.label = "edges";
        lineBuf_ = sg_make_buffer(&l);
    }
}

void Viewer::uploadMesh() {
    if (meshBuf_.id) sg_destroy_buffer(meshBuf_);
    meshBuf_ = {};
    if (!meshVerts_) return;
    sg_buffer_desc d = {};
    d.data = {cpuVerts_.data(), cpuVerts_.size() * sizeof(Vertex)};
    d.label = "mesh";
    meshBuf_ = sg_make_buffer(&d);
}

void Viewer::frameCamera() {
    // Orbit around the center of the hull (a long gun would pull the whole model's center
    // forward); the distance still fits the whole model.
    V3 mn = {1e9f, 1e9f, 1e9f}, mx = {-1e9f, -1e9f, -1e9f};
    V3 hmn = mn, hmx = mx;
    for (auto& g : groups_) {
        bool hull = g.part == "Hull";
        for (auto& v : g.vertices) {
            V3 p = {-v.x, v.y, v.z};
            mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
            mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
            if (hull) {
                hmn = {std::min(hmn.x, p.x), std::min(hmn.y, p.y), std::min(hmn.z, p.z)};
                hmx = {std::max(hmx.x, p.x), std::max(hmx.y, p.y), std::max(hmx.z, p.z)};
            }
        }
    }
    if (mn.x > mx.x) return;
    target_ = hmn.x <= hmx.x ? scale(add(hmn, hmx), 0.5f) : scale(add(mn, mx), 0.5f);
    dist_ = std::sqrt(dot(sub(mx, mn), sub(mx, mn))) * 1.3f;
    yaw_ = 0.74f;  // front three-quarter view (the game's forward is +z)
    pitch_ = 0.35f;
}

void Viewer::configure(bool resetCamera) {
    groups_ = wot::assemble(vehicle_, meshes_, chassis_, turret_, gun_);
    hover_ = -1;
    recolor();
    rebuildBuffers();
    if (resetCamera) frameCamera();
}

// ============================================================== camera and picking

Viewer::Camera Viewer::camera() const {
    Camera c;
    float w = (float)std::max(1, sapp_width()), h = (float)std::max(1, sapp_height());
    c.eye = add(target_, scale(V3{std::cos(pitch_) * std::sin(yaw_), std::sin(pitch_), std::cos(pitch_) * std::cos(yaw_)}, dist_));
    c.f = normalize(sub(target_, c.eye));
    c.s = normalize(cross(c.f, {0, 1, 0}));
    c.u = cross(c.s, c.f);
    float view[16] = {c.s.x, c.u.x, -c.f.x, 0, c.s.y, c.u.y, -c.f.y, 0, c.s.z, c.u.z, -c.f.z, 0,
                      -dot(c.s, c.eye), -dot(c.u, c.eye), dot(c.f, c.eye), 1};
    c.aspect = w / h;
    c.t = 1.0f / std::tan(0.8f / 2);
    float n = dist_ * 0.01f, f = dist_ * 10;
    float proj[16] = {c.t / c.aspect, 0, 0, 0, 0, c.t, 0, 0, 0, 0, 0, -1, 0, 0, 0, 0};
    if (sg_query_backend() == SG_BACKEND_GLCORE) {  // clip z in [-1, 1]
        proj[10] = (f + n) / (n - f);
        proj[14] = 2 * f * n / (n - f);
    } else {  // D3D / Metal: clip z in [0, 1]
        proj[10] = f / (n - f);
        proj[14] = f * n / (n - f);
    }
    mul(proj, view, c.mvp);
    return c;
}

int Viewer::pick(float mx, float my) const {
    Camera c = camera();
    float w = (float)sapp_width(), h = (float)sapp_height();
    float nx = (mx / w * 2 - 1) / c.t * c.aspect, ny = (1 - my / h * 2) / c.t;
    V3 d = add(add(c.f, scale(c.s, nx)), scale(c.u, ny)), o = c.eye;
    float best = 1e30f;
    int bestTri = -1;
    for (size_t t = 0; t < cpuGroup_.size(); ++t) {  // Moller-Trumbore
        const Vertex* v = &cpuVerts_[t * 3];
        V3 p0 = {v[0].pos[0], v[0].pos[1], v[0].pos[2]};
        V3 e1 = sub(V3{v[1].pos[0], v[1].pos[1], v[1].pos[2]}, p0), e2 = sub(V3{v[2].pos[0], v[2].pos[1], v[2].pos[2]}, p0);
        V3 p = cross(d, e2);
        float det = dot(e1, p);
        if (std::fabs(det) < 1e-12f) continue;
        V3 s = sub(o, p0);
        float uu = dot(s, p) / det;
        if (uu < 0 || uu > 1) continue;
        V3 q = cross(s, e1);
        float vv = dot(d, q) / det;
        if (vv < 0 || uu + vv > 1) continue;
        float dd = dot(e2, q) / det;
        if (dd > 0 && dd < best) { best = dd; bestTri = (int)t; }
    }
    return bestTri < 0 ? -1 : cpuGroup_[bestTri];
}

// ============================================================== penetration mode

void Viewer::setMode(Mode m) {
    if (mode_ == m) return;
    mode_ = m;
    legendHover_ = -1;
    recolor();
    rebuildBuffers();  // armor colors back, or penetration colors (rebuildBuffers runs the tracer)
}

std::string Viewer::setAttacker(Context& ctx, const std::string& id) {
    Game& g = *ctx.game;
    try {
        const wot::VehicleInfo* info = g.info(id);
        wot::Vehicle v = wot::loadVehicle(*g.pkgs, id, info ? info->nation : "");
        std::vector<wot::Component> guns;
        for (auto& t : v.turrets)
            for (auto& gun : t.guns)
                if (std::none_of(guns.begin(), guns.end(), [&](const wot::Component& c) { return c.name == gun.name; }))
                    guns.push_back(gun);
        if (guns.empty()) throw std::runtime_error("the vehicle has no guns");
        attacker_ = std::move(v);
        attackerGuns_ = std::move(guns);
        attackerId_ = id;
        attackerGun_ = (int)attackerGuns_.size() - 1;  // the top gun
        attackerError_.clear();
        loadAttackerShells(ctx);
        return "";
    } catch (const std::exception& e) {
        char msg[512];
        snprintf(msg, sizeof msg, tr("Cannot load %s: %s"), g.displayName(id, false).c_str(), e.what());
        attackerError_ = msg;
        return attackerError_;
    }
}

void Viewer::loadAttackerShells(Context& ctx) {
    shells_.clear();
    shell_ = 0;
    if (attackerGun_ >= 0 && attackerGun_ < (int)attackerGuns_.size())
        shells_ = wot::loadShells(*ctx.game->pkgs, attacker_.nation, attackerGuns_[attackerGun_]);
    penDirty_ = true;
}

// The penetration-chance scale: deep red (no chance) through amber and yellow to green (certain).
void Viewer::chanceColor(float chance, float out[3]) const {
    static const float stops[5][3] = {{0.58f, 0.12f, 0.09f}, {0.84f, 0.38f, 0.12f}, {0.92f, 0.78f, 0.22f},
                                      {0.52f, 0.70f, 0.20f}, {0.17f, 0.53f, 0.17f}};
    float x = std::clamp(chance, 0.0f, 1.0f) * 4;
    int i = std::min(3, (int)x);
    float k = x - i;
    for (int j = 0; j < 3; ++j) out[j] = stops[i][j] + (stops[i + 1][j] - stops[i][j]) * k;
}

namespace {

wot::Vec3 toGame(V3 v) { return {-v.x, v.y, v.z}; }  // view space mirrors x

}  // namespace

wot::ShotResult Viewer::traceShot(V3 eye, V3 dir) const {
    std::vector<wot::RayHit> hits;
    bvh_.hits(toGame(eye), toGame(dir), 0, hits);
    std::vector<wot::PlateInput> faces;
    faces.reserve(hits.size());
    for (auto& h : hits) {
        const auto& g = groups_[cpuGroup_[h.tri]];
        faces.push_back({h.t, h.cosine, g.thickness, g.spaced, cpuGroup_[h.tri]});
    }
    const wot::Shell* s = shell();
    if (!s) return {};
    return wot::evaluateShot(*s, s->piercingAt(distance_), faces);
}

// Colors every visible triangle by what a shot from the camera does when it lands there first:
// the ray goes from the camera through the triangle's center and starts just in front of it.
void Viewer::updatePenetration() {
    if (mode_ != Mode::Penetration || !meshVerts_) return;
    Camera cam = camera();
    V3 d = sub(cam.eye, penEye_);
    if (!penDirty_ && dot(d, d) < 1e-10f * dist_ * dist_) return;
    penEye_ = cam.eye;
    penDirty_ = false;
    const wot::Shell* s = shell();
    size_t tris = cpuGroup_.size();
    std::vector<unsigned char> key(tris, kPenNone);
    std::vector<float> chance(tris, 0);
    if (s) {
        const float pen = s->piercingAt(distance_);
        wot::Vec3 eye = toGame(cam.eye);
        auto work = [&](size_t from, size_t to) {
            std::vector<wot::RayHit> hits;
            std::vector<wot::PlateInput> faces;
            for (size_t t = from; t < to; ++t) {
                const auto& g = groups_[cpuGroup_[t]];
                if (g.thickness <= 0) continue;  // modules and 0 mm faces: no result of their own
                const Vertex* v = &cpuVerts_[t * 3];
                wot::Vec3 c = {-(v[0].pos[0] + v[1].pos[0] + v[2].pos[0]) / 3, (v[0].pos[1] + v[1].pos[1] + v[2].pos[1]) / 3,
                               (v[0].pos[2] + v[1].pos[2] + v[2].pos[2]) / 3};
                wot::Vec3 dir = {c.x - eye.x, c.y - eye.y, c.z - eye.z};
                float len = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
                if (len <= 0) continue;
                dir = {dir.x / len, dir.y / len, dir.z / len};
                const float back = 0.02f;  // start 2 cm in front of the face
                bvh_.hits({c.x - dir.x * back, c.y - dir.y * back, c.z - dir.z * back}, dir, 0, hits);
                faces.clear();
                bool self = false;
                for (auto& h : hits) {
                    const auto& hg = groups_[cpuGroup_[h.tri]];
                    if ((size_t)h.tri == t) {
                        if (h.cosine >= 0) break;  // the camera sees the back of this face: it can't be hit first
                        self = true;
                    }
                    faces.push_back({h.t, h.cosine, hg.thickness, hg.spaced, cpuGroup_[h.tri]});
                }
                if (!self) continue;
                wot::ShotResult r = wot::evaluateShot(*s, pen, faces);
                chance[t] = r.chance;
                PenKey k = r.outcome == wot::Outcome::Penetrates ? (r.chance >= 0.995f ? kPenYes : kPenMaybe)
                         : r.outcome == wot::Outcome::Blocked    ? kPenNo
                         : r.outcome == wot::Outcome::Ricochet   ? kPenRicochet
                                                                 : kPenNoDamage;
                key[t] = (unsigned char)k;
            }
        };
        unsigned n = std::clamp(std::thread::hardware_concurrency(), 1u, 16u);
        std::vector<std::thread> pool;
        size_t chunk = (tris + n - 1) / n;
        for (unsigned i = 1; i < n && i * chunk < tris; ++i) pool.emplace_back(work, i * chunk, std::min(tris, (i + 1) * chunk));
        work(0, std::min(tris, chunk));
        for (auto& th : pool) th.join();
    }
    for (size_t t = 0; t < tris; ++t) {
        float c[3];
        switch (key[t]) {
        case kPenYes: chanceColor(1, c); break;
        case kPenMaybe: chanceColor(chance[t], c); break;
        case kPenNo: chanceColor(0, c); break;
        case kPenRicochet: memcpy(c, kRicochetColor, sizeof c); break;
        case kPenNoDamage: memcpy(c, kNoDamageColor, sizeof c); break;
        default: memcpy(c, kDimColor, sizeof c); break;
        }
        for (int k = 0; k < 3; ++k) {
            Vertex& v = cpuVerts_[t * 3 + k];
            memcpy(v.col, c, sizeof c);
            v.key = (float)key[t];
        }
    }
    uploadMesh();
}

// ============================================================== UI

bool Viewer::ui(Context& ctx) {
    Game& g = *ctx.game;
    ImGuiIO& io = ImGui::GetIO();
    // Esc goes back to the tree, unless it is closing an open dropdown list
    bool back = ImGui::IsKeyPressed(ImGuiKey_Escape) && !io.WantTextInput &&
                !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel);

    // Top bar as an overlay: no background (only a soft fade from the top edge for legibility), so
    // the 3D view uses the whole window. Only the back button takes the mouse; the vehicle header
    // is drawn on the background layer and never blocks orbiting / panning.
    const float W = io.DisplaySize.x;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, kTopBar + 24), IM_COL32(10, 11, 14, 170), IM_COL32(10, 11, 14, 170),
                                IM_COL32(10, 11, 14, 0), IM_COL32(10, 11, 14, 0));

    // back: chevron + "TECH TREE" (a small window so only this area captures the mouse)
    const char* crumb = tr("TECH TREE");
    const float crumbSize = 18;
    ImVec2 cs = ctx.fonts.bold->CalcTextSizeA(crumbSize, FLT_MAX, 0, crumb);
    const float bx = 14, bw = 34 + cs.x + 16, bh = kTopBar - 16;
    ImGui::SetNextWindowPos(ImVec2(bx, 8));
    ImGui::SetNextWindowSize(ImVec2(bw, bh));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    ImGui::Begin("##viewerback", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                              ImGuiWindowFlags_NoBackground);
    if (ImGui::InvisibleButton("##back", ImVec2(bw, bh))) back = true;
    bool hov = ImGui::IsItemHovered(), act = ImGui::IsItemActive();
    if (hov) ImGui::SetTooltip("%s", tr("Back to the tech tree (Esc)"));
    ImGui::End();
    ImGui::PopStyleVar(2);
    const float cy = kTopBar / 2;
    // a chevron in a ring, brighter on hover, darker while pressed
    const ImU32 backCol = act ? IM_COL32(200, 202, 206, 255) : hov ? IM_COL32(236, 232, 224, 255) : IM_COL32(150, 154, 160, 255);
    const ImVec2 bc(bx + 16, cy);
    if (hov) dl->AddCircleFilled(bc, 15, IM_COL32(237, 230, 217, act ? 30 : 18));
    dl->AddCircle(bc, 15, IM_COL32(237, 230, 217, hov ? 110 : 55), 0, 1.5f);
    ImVec2 chev[3] = {ImVec2(bc.x + 3, bc.y - 6), ImVec2(bc.x - 3, bc.y), ImVec2(bc.x + 3, bc.y + 6)};
    dl->AddPolyline(chev, 3, backCol, ImDrawFlags_None, 2.0f);
    dl->AddText(ctx.fonts.bold, crumbSize, ImVec2(bx + 34, cy - cs.y / 2), hov ? IM_COL32(230, 232, 236, 255) : IM_COL32(150, 154, 160, 255), crumb);
    float x = bx + bw + 12;
    dl->AddLine(ImVec2(x, cy - 16), ImVec2(x, cy + 16), IM_COL32(255, 255, 255, 50));
    x += 22;

    // the vehicle, like the game's vehicle header: flag, tier, class mark, name, all in the
    // condensed title font (premium vehicles in the game's premium colors)
    const wot::VehicleInfo* info = g.info(id_);
    if (info) {
        bool premium = g.trees.count(info->nation) && g.trees[info->nation].premium.find(info->id);
        const float fs = 36;
        const Texture& flag = nationFlag(ctx, info->nation);
        if (flag.valid()) dl->AddImage(flag.id(), ImVec2(x, cy - 19), ImVec2(x + 54, cy + 19));
        x += 54 + 18;
        const char* tier = romanTier(info->tier);
        ImVec2 ts = ctx.fonts.title->CalcTextSizeA(fs, FLT_MAX, 0, tier);
        dl->AddText(ctx.fonts.title, fs, ImVec2(x, cy - ts.y / 2), premium ? IM_COL32(232, 190, 110, 255) : IM_COL32(214, 214, 216, 255), tier);
        x += ts.x + 16;
        drawClassMark(dl, ImVec2(x + 15, cy), 26, info->cls, premium ? IM_COL32(232, 190, 110, 255) : IM_COL32(214, 214, 216, 255));
        x += 30 + 16;
        std::string name = g.displayName(id_, false);
        ImVec2 ns = ctx.fonts.title->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
        dl->AddText(ctx.fonts.title, fs, ImVec2(x, cy - ns.y / 2), premium ? IM_COL32(255, 228, 192, 255) : IM_COL32(240, 240, 242, 255),
                    name.c_str());
    }

    modelPanel(ctx, 0);
    updatePenetration();  // after the panel, which may change the shell or the distance

    if (mode_ == Mode::Penetration && hover_ >= 0 && !io.WantCaptureMouse) {
        penetrationTooltip(ctx);
    } else if (hover_ >= 0 && hover_ < (int)groups_.size() && !io.WantCaptureMouse) {
        const auto& gr = groups_[hover_];
        ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
        bg.w = 0.6f;  // a bit see-through: it sits on the model
        ImGui::PushStyleColor(ImGuiCol_PopupBg, bg);
        ImGui::BeginTooltip();
        ImGui::PushFont(ctx.fonts.bold, 16);  // header, like the tech tree's tooltips
        ImGui::TextUnformatted(tr(gr.part.c_str()));
        ImGui::PopFont();
        if (gr.thickness < 0) ImGui::TextUnformatted(tr("Module (not armor)"));
        else ImGui::Text(tr("%g mm"), gr.thickness);
        ImGui::EndTooltip();
        ImGui::PopStyleColor();
    }
    return back;
}

void Viewer::modelPanel(Context& ctx, float top) {
    // Docked to the right edge like the game's armor inspector: no box, no title bar, can't be
    // moved, collapsed or resized; a dark tint from the right edge keeps it readable.
    ImGuiIO& io = ImGui::GetIO();
    // sized like the game's rem, but never below 1 so it stays readable in small windows
    const float rem = std::max(1.0f, io.DisplaySize.y / 1080.0f);
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    const float panelW = 360 * rem;
    const float x0 = W - panelW;  // flush with the top-right corner
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    const ImU32 tint = IM_COL32(29, 35, 39, 200), clear = IM_COL32(29, 35, 39, 0);
    bg->AddRectFilledMultiColor(ImVec2(x0 - 90 * rem, 0), ImVec2(x0, H), clear, tint, tint, clear);
    bg->AddRectFilled(ImVec2(x0, 0), ImVec2(W, H), tint);

    PanelUi ui{ctx, rem};
    ImGui::SetNextWindowPos(ImVec2(x0, top), ImGuiCond_Always);
    // the whole height of the tinted strip; the contents scroll when they don't fit
    ImGui::SetNextWindowSize(ImVec2(panelW, H - top), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16 * rem, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 6 * rem);
    ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, IM_COL32(237, 230, 217, 14));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(237, 230, 217, 100));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, IM_COL32(237, 230, 217, 150));
    ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, IM_COL32(237, 230, 217, 190));
    ImGui::Begin("##model", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
                                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
    const wot::Vehicle& v = vehicle_;

    ui.titleBar(tr("Configuration"), kTopBar);  // as tall as the vehicle header, so the titles line up
    int tab = mode_ == Mode::Armor ? 0 : 1;
    if (ui.tabs(tr("Armor"), tr("Penetration"), &tab)) setMode(tab ? Mode::Penetration : Mode::Armor);
    const bool pen = mode_ == Mode::Penetration;
    // the target's modules and the display options live on the Armor tab and apply to both
    if (!pen) {
        if (ui.dropdown(tr("Chassis"), &chassis_, v.chassis)) configure(false);
        if (ui.dropdown(tr("Turret"), &turret_, v.turrets)) {
            gun_ = (int)v.turrets[turret_].guns.size() - 1;
            configure(false);
        }
        if (ui.dropdown(tr("Gun"), &gun_, v.turrets[turret_].guns)) configure(false);
    }

    if (pen) {
        ui.header(tr("Attacker"));
        ImGui::PushID("attacker");
        const wot::VehicleInfo* ai = ctx.game->info(attackerId_);
        if (ui.vehicleButton(ai, attackerId_.empty() ? std::string(tr("Choose a vehicle")) : ctx.game->displayName(attackerId_, false)))
            ImGui::OpenPopup("##attackerpick");
        attackerPicker(ctx, rem, x0 - 8 * rem, ImGui::GetItemRectMin().y);
        if (!attackerError_.empty()) { ui.note(attackerError_.c_str(), IM_COL32(230, 120, 100, 255)); ui.space(6); }
        if (!attackerGuns_.empty()) {
            if (ui.dropdown(tr("Gun"), &attackerGun_, attackerGuns_)) loadAttackerShells(ctx);
            if (ui.shellCards(shells_, &shell_, distance_)) penDirty_ = true;
            if (shells_.empty()) ui.note(tr("This gun has no shells to compare."), kTertiary);
            if (ui.slider(tr("Distance"), &distance_, 0, 500, 10, tr("%.0f m"))) penDirty_ = true;
        }
        ImGui::PopID();
    }

    if (!pen) {
        ui.separator();
        ui.header(tr("Display"));
        for (int i = 0; i < 4; ++i)
            if (ui.checkbox(tr(kParts[i]), &partVisible_[i])) rebuildBuffers();
        ui.checkbox(tr("Triangle edges"), &edges_);
        if (ui.checkbox(tr("Highlight primary armor"), &highlightPrimary_)) { recolor(); rebuildBuffers(); }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 22);
            ImGui::TextUnformatted(tr("The front, side and rear plates the game uses for the vehicle's nominal armor values."));
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        }
    }

    ui.separator();
    if (pen) {
        ui.header(tr("Result from this view"));
        float c[3];
        int legendHover = -1;
        chanceColor(1, c);
        if (ui.legendRow(c, tr("Penetrates"))) legendHover = kPenYes;
        chanceColor(0.5f, c);
        if (ui.legendRow(c, tr("May penetrate (spread \xc2\xb1" "25%)"))) legendHover = kPenMaybe;
        chanceColor(0, c);
        if (ui.legendRow(c, tr("Won't penetrate"))) legendHover = kPenNo;
        if (ui.legendRow(kRicochetColor, tr("Ricochet"))) legendHover = kPenRicochet;
        if (ui.legendRow(kNoDamageColor, tr("No damage (spaced armor, tracks, misses)"))) legendHover = kPenNoDamage;
        legendHover_ = legendHover;
        ui.space(12);
        ImGui::PushFont(ctx.fonts.ui, 14 * rem);
        ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(142, 134, 125, 190));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + ui.width());
        ImGui::TextUnformatted(tr("Shots come from the camera. Rotate the model to change the angle."));
        ImGui::PopTextWrapPos();
        ImGui::PopStyleColor();
        ImGui::PopFont();
        ui.space(12);
        ImGui::End();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);
        return;
    }
    ui.header(tr("Armor"));
    // the fixed rows only when the model has such groups
    bool hasZero = false, hasModule = false;
    for (auto& g : groups_) {
        hasZero |= g.thickness == 0;
        hasModule |= g.thickness < 0;
    }
    // The legend scrolls on its own when the panel would run past the window bottom; the
    // configuration and display options above it stay in place.
    const float rowH = 25 * rem, hintH = 14 * rem * 1.3f + 26 * rem;
    float legendH = (distinct_.size() + hasZero + hasModule) * rowH;
    float room = H - 10 * rem - ImGui::GetCursorScreenPos().y - hintH - 8 * rem;
    ImGui::BeginChild("##legend", ImVec2(0, std::max(rowH * 3, std::min(legendH, room))));
    // hovering a row highlights that armor on the model, like hovering the model itself
    int legendHover = -1;
    for (size_t r = distinct_.size(); r-- > 0;) {
        float c[3];
        gradient(distinct_.size() > 1 ? (float)r / (distinct_.size() - 1) : 0, c);
        char t[32];
        snprintf(t, sizeof t, tr("%g mm"), distinct_[r]);
        if (ui.legendRow(c, t)) legendHover = (int)r;
    }
    if (hasZero && ui.legendRow(kZeroColor, tr("0 mm (no armor)"))) legendHover = (int)distinct_.size();
    if (hasModule && ui.legendRow(kModuleColor, tr("Module (not armor)"))) legendHover = (int)distinct_.size() + 1;
    legendHover_ = legendHover;
    ImGui::EndChild();

    ui.space(12);
    ImGui::PushFont(ctx.fonts.ui, 14 * rem);
    ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(142, 134, 125, 190));
    ImGui::TextUnformatted(tr("Drag: rotate | right-drag: pan | wheel: zoom"));
    ImGui::PopStyleColor();
    ImGui::PopFont();
    ui.space(12);
    ImGui::End();
    ImGui::PopStyleColor(4);
    ImGui::PopStyleVar(3);
}

void Viewer::attackerPicker(Context& ctx, float rem, float right, float top) {
    Game& g = *ctx.game;
    const float w = 440 * rem, H = ImGui::GetIO().DisplaySize.y;
    const float y = std::clamp(top, kTopBar, std::max(kTopBar, H - 560 * rem - 10 * rem));
    const float h = std::min(560 * rem, H - y - 10 * rem);
    ImGui::SetNextWindowPos(ImVec2(right - w, y));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12 * rem, 12 * rem));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 2 * rem);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2 * rem);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8 * rem, 6 * rem));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6 * rem, 6 * rem));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(24, 26, 29, 248));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(237, 230, 217, 40));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(237, 230, 217, 12));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(237, 230, 217, 20));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(237, 230, 217, 26));
    ImGui::PushStyleColor(ImGuiCol_Text, kPrimary);
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, kTertiary);
    ImGui::PushStyleColor(ImGuiCol_Button, IM_COL32(237, 230, 217, 16));  // the filters' arrow boxes
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(237, 230, 217, 30));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, IM_COL32(237, 230, 217, 40));
    ImGui::PushStyleColor(ImGuiCol_Header, IM_COL32(237, 230, 217, 20));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, IM_COL32(237, 230, 217, 32));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, IM_COL32(237, 230, 217, 44));
    if (ImGui::BeginPopup("##attackerpick")) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) ImGui::CloseCurrentPopup();
        ImGui::PushFont(ctx.fonts.ui, 16 * rem);
        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(-1);
        ImGui::InputTextWithHint("##find", tr("Search vehicles"), attackerSearch_, sizeof attackerSearch_);

        // filters: tier, class, nation
        const char* tiers[] = {tr("All tiers"), "I", "II", "III", "IV", "V", "VI", "VII", "VIII", "IX", "X", "XI"};
        static const char* classes[] = {"All classes", "LT", "MT", "HT", "TD", "SPG"};
        const char* classNames[] = {tr("All classes"), tr("Light tanks"), tr("Medium tanks"), tr("Heavy tanks"), tr("Tank destroyers"), tr("SPGs")};
        float fw = (ImGui::GetContentRegionAvail().x - 12 * rem) / 3;
        ImGui::SetNextItemWidth(fw);
        ImGui::Combo("##tier", &filterTier_, tiers, IM_ARRAYSIZE(tiers));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fw);
        ImGui::Combo("##class", &filterClass_, classNames, IM_ARRAYSIZE(classNames));
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fw);
        std::string nationLabel = filterNation_ > 0 && filterNation_ <= (int)g.nations.size() ? g.nationName(g.nations[filterNation_ - 1]) : tr("All nations");
        if (ImGui::BeginCombo("##nation", nationLabel.c_str())) {
            if (ImGui::Selectable(tr("All nations"), filterNation_ == 0)) filterNation_ = 0;
            for (size_t i = 0; i < g.nations.size(); ++i)
                if (ImGui::Selectable(g.nationName(g.nations[i]).c_str(), filterNation_ == (int)i + 1)) filterNation_ = (int)i + 1;
            ImGui::EndCombo();
        }

        if (attackerOrder_.empty()) {  // highest tier first, then by name
            std::vector<std::string> names(g.vehicles.size());
            std::vector<char> inTree(g.vehicles.size());
            std::set<std::string> treeNames;
            for (size_t i = 0; i < names.size(); ++i) {
                const auto& v = g.vehicles[i];
                names[i] = lowerCase(g.displayName(v.id, false));
                auto t = g.trees.find(v.nation);
                inTree[i] = t != g.trees.end() && (t->second.research.find(v.id) || t->second.premium.find(v.id));
                if (inTree[i]) treeNames.insert(names[i]);
            }
            // event and special copies of a tech-tree vehicle carry the same name: keep the tree's one
            for (size_t i = 0; i < names.size(); ++i)
                if (!isTechnicalEntry(g.vehicles[i].id) && (inTree[i] || !treeNames.count(names[i]))) attackerOrder_.push_back((int)i);
            std::stable_sort(attackerOrder_.begin(), attackerOrder_.end(), [&](int a, int b) {
                return g.vehicles[a].tier != g.vehicles[b].tier ? g.vehicles[a].tier > g.vehicles[b].tier : names[a] < names[b];
            });
        }
        std::string needle = lowerCase(attackerSearch_);
        ImGui::BeginChild("##vehicles", ImVec2(0, 0));
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowH = 32 * rem, fs = 16 * rem;
        int shown = 0;
        for (int idx : attackerOrder_) {
            const wot::VehicleInfo& v = g.vehicles[idx];
            if (filterTier_ && v.tier != filterTier_) continue;
            if (filterClass_ && v.cls != classes[filterClass_]) continue;
            if (filterNation_ && (filterNation_ > (int)g.nations.size() || v.nation != g.nations[filterNation_ - 1])) continue;
            std::string name = g.displayName(v.id, false);
            if (!needle.empty() && lowerCase(name).find(needle) == std::string::npos && lowerCase(v.id).find(needle) == std::string::npos)
                continue;
            ++shown;
            ImGui::PushID(idx);
            float iw = ImGui::GetContentRegionAvail().x;
            bool clicked = ImGui::InvisibleButton("##v", ImVec2(iw, rowH));
            ImGui::PopID();
            if (!ImGui::IsItemVisible()) continue;
            bool hov = ImGui::IsItemHovered(), sel = v.id == attackerId_;
            ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
            if (hov || sel) dl->AddRectFilled(a, b, IM_COL32(237, 230, 217, hov ? 26 : 14), 2 * rem);
            float x = a.x + 8 * rem, cy = (a.y + b.y) / 2;
            drawClassMark(dl, ImVec2(x + 9 * rem, cy), 15 * rem, v.cls, hov || sel ? kPrimary : kSecondary);
            x += 24 * rem;
            const char* tier = romanTier(v.tier);
            ImVec2 ts = ctx.fonts.bold->CalcTextSizeA(fs, FLT_MAX, 0, tier);
            dl->AddText(ctx.fonts.bold, fs, ImVec2(x + (30 * rem - ts.x) / 2, cy - ts.y / 2), kSecondary, tier);
            x += 36 * rem;
            std::string nation = g.nationName(v.nation);
            ImVec2 nsz = ctx.fonts.ui->CalcTextSizeA(14 * rem, FLT_MAX, 0, nation.c_str());
            float nx = b.x - 8 * rem - nsz.x;
            dl->AddText(ctx.fonts.ui, 14 * rem, ImVec2(nx, cy - nsz.y / 2), kTertiary, nation.c_str());
            dl->PushClipRect(ImVec2(x, a.y), ImVec2(nx - 8 * rem, b.y), true);
            ImVec2 ns = ctx.fonts.ui->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
            dl->AddText(ctx.fonts.ui, fs, ImVec2(x, cy - ns.y / 2), hov || sel ? kPrimary : kSecondary, name.c_str());
            dl->PopClipRect();
            if (clicked) {
                setAttacker(ctx, v.id);
                ImGui::CloseCurrentPopup();
            }
        }
        if (!shown) ImGui::TextDisabled("%s", tr("No vehicles found"));
        ImGui::EndChild();
        ImGui::PopFont();
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(13);
    ImGui::PopStyleVar(5);
}

void Viewer::penetrationTooltip(Context& ctx) {
    Camera c = camera();
    float w = (float)sapp_width(), h = (float)sapp_height();
    float nx = (mouseX_ / w * 2 - 1) / c.t * c.aspect, ny = (1 - mouseY_ / h * 2) / c.t;
    V3 d = normalize(add(add(c.f, scale(c.s, nx)), scale(c.u, ny)));
    wot::ShotResult r = traceShot(c.eye, d);
    const wot::Shell* s = shell();

    ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_PopupBg);
    bg.w = 0.6f;
    ImGui::PushStyleColor(ImGuiCol_PopupBg, bg);
    ImGui::BeginTooltip();
    ImGui::PushFont(ctx.fonts.bold, 16);
    const char* part = !r.plates.empty() ? groups_[r.plates[0].group].part.c_str() : groups_[hover_].part.c_str();
    ImGui::TextUnformatted(tr(part));
    ImGui::PopFont();
    if (!s) {
        ImGui::TextUnformatted(tr("Choose a shell"));
    } else if (r.plates.empty()) {
        ImGui::TextUnformatted(tr("No armor in the way"));
    } else {
        int last = r.stopPlate >= 0 ? r.stopPlate : (int)r.plates.size() - 1;
        for (int i = 0; i <= last && i < (int)r.plates.size(); ++i) {
            const wot::Plate& p = r.plates[i];
            char line[160];
            snprintf(line, sizeof line, tr("%g mm at %.0f\xc2\xb0, effective %.0f mm"), p.thickness, p.angle, p.effective);
            ImGui::Text("%s%s%s", i ? tr("then ") : "", p.spaced ? tr("spaced ") : "", line);
        }
        float sum = 0;
        for (int i = 0; i <= last && i < (int)r.plates.size(); ++i) sum += r.plates[i].effective;
        if (last > 0) ImGui::Text(tr("Effective in total: %.0f mm"), sum);
        ImGui::Text(tr("Penetration: %.0f mm (%.0f-%.0f)"), s->piercingAt(distance_), s->piercingAt(distance_) * 0.75f, s->piercingAt(distance_) * 1.25f);
        float col[3];
        switch (r.outcome) {
        case wot::Outcome::Penetrates:
            chanceColor(r.chance, col);
            ImGui::TextColored(ImVec4(col[0] * 1.3f, col[1] * 1.3f, col[2] * 1.3f, 1), tr("Penetrates: %.0f%% chance"), r.chance * 100);
            break;
        case wot::Outcome::Blocked:
            ImGui::TextColored(ImVec4(0.95f, 0.45f, 0.35f, 1), "%s", tr("Won't penetrate"));
            break;
        case wot::Outcome::Ricochet:
            ImGui::TextColored(ImVec4(kRicochetColor[0] * 1.2f, kRicochetColor[1] * 1.2f, kRicochetColor[2] * 1.2f, 1), "%s", tr("Ricochet"));
            break;
        case wot::Outcome::NoDamage:
            ImGui::TextColored(ImVec4(0.75f, 0.78f, 0.80f, 1), "%s", r.stopPlate >= 0 ? tr("No damage: stopped by spaced armor or tracks")
                                                                                      : tr("No damage: misses the main armor"));
            break;
        }
    }
    ImGui::EndTooltip();
    ImGui::PopStyleColor();
}

// ============================================================== rendering and input

void Viewer::render() {
    if (!meshVerts_) return;
    Camera cam = camera();
    VsParams p = {};
    memcpy(p.mvp, cam.mvp, sizeof p.mvp);
    p.params[0] = (float)hover_;
    p.params[1] = 0.45f;
    p.params[2] = (float)legendHover_;
    p.params[3] = mode_ == Mode::Penetration ? 1.0f : 0.0f;  // penetration legend: grey out the other results
    V3 light = normalize(add(add(scale(cam.f, -1.0f), scale(cam.u, 0.6f)), scale(cam.s, 0.3f)));
    p.light[0] = light.x;
    p.light[1] = light.y;
    p.light[2] = light.z;
    sg_apply_pipeline(meshPip_);
    sg_bindings b = {};
    b.vertex_buffers[0] = meshBuf_;
    sg_apply_bindings(&b);
    sg_range r = SG_RANGE(p);
    sg_apply_uniforms(0, &r);
    sg_draw(0, meshVerts_, 1);
    if (edges_) {
        sg_apply_pipeline(linePip_);
        sg_bindings lb = {};
        lb.vertex_buffers[0] = lineBuf_;
        sg_apply_bindings(&lb);
        sg_apply_uniforms(0, &r);
        sg_draw(0, lineVerts_, 1);
    }
}

void Viewer::event(const sapp_event* e, bool uiWantsMouse) {
    if (uiWantsMouse && e->type != SAPP_EVENTTYPE_MOUSE_UP && e->type != SAPP_EVENTTYPE_MOUSE_MOVE) return;
    switch (e->type) {
    case SAPP_EVENTTYPE_MOUSE_DOWN:
        if (e->mouse_button == SAPP_MOUSEBUTTON_LEFT) dragRotate_ = true;
        else dragPan_ = true;
        break;
    case SAPP_EVENTTYPE_MOUSE_UP:
        dragRotate_ = dragPan_ = false;
        break;
    case SAPP_EVENTTYPE_MOUSE_MOVE: {
        float dx = e->mouse_x - mouseX_, dy = e->mouse_y - mouseY_;
        mouseX_ = e->mouse_x;
        mouseY_ = e->mouse_y;
        float dpi = sapp_dpi_scale();
        if (dragRotate_) {
            yaw_ -= dx * 0.008f / dpi;
            pitch_ = std::clamp(pitch_ + dy * 0.008f / dpi, -1.55f, 1.55f);
        } else if (dragPan_) {
            Camera c = camera();
            float k = dist_ * 0.0015f / dpi;
            target_ = add(sub(target_, scale(c.s, dx * k)), scale(c.u, dy * k));
        } else {
            hover_ = uiWantsMouse ? -1 : pick(e->mouse_x, e->mouse_y);
        }
        break;
    }
    case SAPP_EVENTTYPE_MOUSE_SCROLL:
        dist_ *= std::exp(-e->scroll_y * 0.1f);
        break;
    default:
        break;
    }
}

}  // namespace app
