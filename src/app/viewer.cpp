#include "viewer.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>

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

void legendSwatch(const float c[3], const char* label) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float s = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + s, p.y + s), toImColor(c), 2);
    ImGui::Dummy(ImVec2(s, s));
    ImGui::SameLine();
    ImGui::TextUnformatted(label);
}

bool comboComponents(const char* label, int* index, const std::vector<wot::Component>& items) {
    bool changed = false;
    if (ImGui::BeginCombo(label, items[*index].name.c_str())) {
        for (size_t i = 0; i < items.size(); ++i)
            if (ImGui::Selectable(items[i].name.c_str(), *index == (int)i)) { *index = (int)i; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

}  // namespace

// ============================================================== setup

void Viewer::init() {
    sg_pipeline_desc pd = {};
    pd.shader = makeMeshShader();
    pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[2].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[3].format = SG_VERTEXFORMAT_FLOAT;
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
    maxThickness_ = std::max(50.0f, distinct_.empty() ? 0.0f : distinct_.back());
    groupColor_.resize(groups_.size() * 3);
    for (size_t i = 0; i < groups_.size(); ++i) {
        float* c = &groupColor_[i * 3];
        const auto& g = groups_[i];
        if (highlightPrimary_ && !g.primary) { memcpy(c, kDimColor, sizeof kDimColor); continue; }
        if (g.thickness < 0) { memcpy(c, kModuleColor, sizeof kModuleColor); continue; }
        if (g.thickness == 0) { memcpy(c, kZeroColor, sizeof kZeroColor); continue; }
        if (colorMode_ == 1) {
            size_t rank = std::lower_bound(distinct_.begin(), distinct_.end(), g.thickness) - distinct_.begin();
            gradient(distinct_.size() > 1 ? (float)rank / (distinct_.size() - 1) : 0, c);
        } else {
            gradient(g.thickness / maxThickness_, c);
        }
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
    for (size_t gi = 0; gi < groups_.size(); ++gi) {
        const auto& g = groups_[gi];
        if (!partVisible_[partIndex(g.part)]) continue;
        const float* c = &groupColor_[gi * 3];
        for (size_t i = 0; i + 2 < g.vertices.size(); i += 3) {
            // Game space is left-handed (x right, y up, z forward): mirror x for a right-handed view.
            V3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = {-g.vertices[i + k].x, g.vertices[i + k].y, g.vertices[i + k].z};
            V3 n = cross(sub(p[1], p[0]), sub(p[2], p[0]));
            for (int k = 0; k < 3; ++k) {
                cpuVerts_.push_back({{p[k].x, p[k].y, p[k].z}, {n.x, n.y, n.z}, {c[0], c[1], c[2]}, (float)gi});
                V3 a = p[k], b = p[(k + 1) % 3];
                lines.insert(lines.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
            }
            cpuGroup_.push_back((int)gi);
        }
    }
    meshVerts_ = (int)cpuVerts_.size();
    lineVerts_ = (int)lines.size() / 3;
    if (meshVerts_) {
        sg_buffer_desc d = {};
        d.data = {cpuVerts_.data(), cpuVerts_.size() * sizeof(Vertex)};
        d.label = "mesh";
        meshBuf_ = sg_make_buffer(&d);
        sg_buffer_desc l = {};
        l.data = {lines.data(), lines.size() * sizeof(float)};
        l.label = "edges";
        lineBuf_ = sg_make_buffer(&l);
    }
}

void Viewer::frameCamera() {
    V3 mn = {1e9f, 1e9f, 1e9f}, mx = {-1e9f, -1e9f, -1e9f};
    for (auto& g : groups_)
        for (auto& v : g.vertices) {
            V3 p = {-v.x, v.y, v.z};
            mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
            mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
        }
    if (mn.x > mx.x) return;
    target_ = scale(add(mn, mx), 0.5f);
    dist_ = std::sqrt(dot(sub(mx, mn), sub(mx, mn))) * 1.3f;
    yaw_ = 2.4f;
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

// ============================================================== UI

bool Viewer::ui(Context& ctx) {
    Game& g = *ctx.game;
    ImGuiIO& io = ImGui::GetIO();
    bool back = ImGui::IsKeyPressed(ImGuiKey_Escape) && !io.WantTextInput;

    // Top bar as an overlay: no background (only a soft fade from the top edge for legibility), so
    // the 3D view uses the whole window. Only the back button takes the mouse; the vehicle header
    // is drawn on the background layer and never blocks orbiting / panning.
    const float W = io.DisplaySize.x;
    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, kTopBar + 24), IM_COL32(10, 11, 14, 170), IM_COL32(10, 11, 14, 170),
                                IM_COL32(10, 11, 14, 0), IM_COL32(10, 11, 14, 0));

    // back: chevron + "TECH TREE" (a small window so only this area captures the mouse)
    const char* crumb = "TECH TREE";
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
    if (hov) ImGui::SetTooltip("Back to the tech tree (Esc)");
    ImGui::End();
    ImGui::PopStyleVar(2);
    const float cy = kTopBar / 2;
    const char* icon = act ? "gui/maps/icons/header_footer/backNavigation_medium_active.png"
                     : hov ? "gui/maps/icons/header_footer/backNavigation_medium_hover.png"
                           : "gui/maps/icons/header_footer/backNavigation_medium_default.png";
    const Texture& chevron = ctx.textures.get(*g.pkgs, icon);
    if (chevron.valid()) dl->AddImage(chevron.id(), ImVec2(bx - 22, cy - 40), ImVec2(bx + 58, cy + 40));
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
        const Texture& flag = ctx.textures.get(*g.pkgs, "gui/maps/icons/tech_tree/nations/" + info->nation + ".png");
        if (flag.valid()) dl->AddImage(flag.id(), ImVec2(x, cy - 19), ImVec2(x + 54, cy + 19));
        x += 54 + 18;
        const char* tier = romanTier(info->tier);
        ImVec2 ts = ctx.fonts.title->CalcTextSizeA(fs, FLT_MAX, 0, tier);
        dl->AddText(ctx.fonts.title, fs, ImVec2(x, cy - ts.y / 2), premium ? IM_COL32(232, 190, 110, 255) : IM_COL32(214, 214, 216, 255), tier);
        x += ts.x + 16;
        const Texture& cls = ctx.textures.get(*g.pkgs, classIconPath(info->cls, premium));
        if (cls.valid()) dl->AddImage(cls.id(), ImVec2(x, cy - 15), ImVec2(x + 30, cy + 15));
        x += 30 + 16;
        std::string name = g.displayName(id_, false);
        ImVec2 ns = ctx.fonts.title->CalcTextSizeA(fs, FLT_MAX, 0, name.c_str());
        dl->AddText(ctx.fonts.title, fs, ImVec2(x, cy - ns.y / 2), premium ? IM_COL32(255, 228, 192, 255) : IM_COL32(240, 240, 242, 255),
                    name.c_str());
    }

    modelPanel(ctx, kTopBar + 10);

    if (hover_ >= 0 && hover_ < (int)groups_.size() && !io.WantCaptureMouse) {
        const auto& gr = groups_[hover_];
        ImGui::BeginTooltip();
        ImGui::Text("%s / %s", gr.part.c_str(), gr.name.c_str());
        ImGui::TextDisabled("%s", gr.component.c_str());
        if (gr.thickness < 0) ImGui::TextUnformatted("module (no armor value)");
        else ImGui::Text("%g mm%s", gr.thickness, gr.primary ? "  (primary)" : "");
        ImGui::TextDisabled("%zu triangles", gr.vertices.size() / 3);
        ImGui::EndTooltip();
    }
    return back;
}

void Viewer::modelPanel(Context& ctx, float top) {
    (void)ctx;
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 370, top), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Model");
    const wot::Vehicle& v = vehicle_;
    ImGui::SetNextItemWidth(-60);
    if (comboComponents("chassis", &chassis_, v.chassis)) configure(false);
    ImGui::SetNextItemWidth(-60);
    if (comboComponents("turret", &turret_, v.turrets)) {
        gun_ = (int)v.turrets[turret_].guns.size() - 1;
        configure(false);
    }
    ImGui::SetNextItemWidth(-60);
    if (comboComponents("gun", &gun_, v.turrets[turret_].guns)) configure(false);
    ImGui::Separator();
    for (int i = 0; i < 4; ++i) {
        size_t tris = 0;
        for (auto& g : groups_)
            if (g.part == kParts[i]) tris += g.vertices.size() / 3;
        char label[64];
        snprintf(label, sizeof label, "%s (%zu tris)", kParts[i], tris);
        if (ImGui::Checkbox(label, &partVisible_[i])) rebuildBuffers();
    }
    ImGui::Checkbox("triangle edges", &edges_);
    if (ImGui::Checkbox("highlight primary armor", &highlightPrimary_)) { recolor(); rebuildBuffers(); }
    ImGui::TextUnformatted("colors");
    bool cm = ImGui::RadioButton("thickness scale", &colorMode_, 0);
    ImGui::SameLine();
    cm |= ImGui::RadioButton("by rank", &colorMode_, 1);
    if (cm) { recolor(); rebuildBuffers(); }
    ImGui::Separator();
    if (colorMode_ == 0) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = 10;
        auto* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 3; ++i) {
            float a[3], b[3];
            gradient(i / 3.0f, a);
            gradient((i + 1) / 3.0f, b);
            dl->AddRectFilledMultiColor(ImVec2(p.x + w * i / 3, p.y), ImVec2(p.x + w * (i + 1) / 3, p.y + h), toImColor(a),
                                        toImColor(b), toImColor(b), toImColor(a));
        }
        ImGui::Dummy(ImVec2(w, h));
        ImGui::TextDisabled("0");
        ImGui::SameLine(w - ImGui::CalcTextSize("000 mm").x);
        ImGui::TextDisabled("%g mm", maxThickness_);
    } else {
        for (auto it = distinct_.rbegin(); it != distinct_.rend(); ++it) {
            float c[3];
            size_t rank = std::lower_bound(distinct_.begin(), distinct_.end(), *it) - distinct_.begin();
            gradient(distinct_.size() > 1 ? (float)rank / (distinct_.size() - 1) : 0, c);
            char t[32];
            snprintf(t, sizeof t, "%g mm", *it);
            legendSwatch(c, t);
        }
    }
    legendSwatch(kZeroColor, "0 mm (no armor)");
    legendSwatch(kModuleColor, "module (not armor)");
    ImGui::Separator();
    ImGui::TextDisabled("drag: rotate | right-drag: pan | wheel: zoom");
    ImGui::End();
}

// ============================================================== rendering and input

void Viewer::render() {
    if (!meshVerts_) return;
    Camera cam = camera();
    VsParams p = {};
    memcpy(p.mvp, cam.mvp, sizeof p.mvp);
    p.params[0] = (float)hover_;
    p.params[1] = 0.45f;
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
