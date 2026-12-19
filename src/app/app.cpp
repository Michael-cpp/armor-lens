// armor-lens - native viewer for World of Tanks armor collision models.
//
// sokol_app (window, input) + sokol_gfx (D3D11 / Metal / OpenGL) + Dear ImGui (UI).
// Usage: armor-lens [game dir] [vehicle id]      opens the viewer
//        armor-lens --check-all [game dir]       parses every vehicle, prints a report, no window
// The game directory is remembered in armor-lens.ini next to the exe.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <set>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

#include "imgui.h"
#include "sokol_app.h"
#include "sokol_gfx.h"
#include "sokol_glue.h"
#include "sokol_log.h"
#include "util/sokol_imgui.h"

#include "../vehicle.h"
#include "shaders.h"

namespace fs = std::filesystem;
using namespace wot;

namespace {

// ============================================================== small math

struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 normalize(V3 a) { float l = std::sqrt(dot(a, a)); return l > 0 ? a * (1 / l) : a; }

void mul(const float* a, const float* b, float* out) {  // column-major out = a * b
    float r[16];
    for (int c = 0; c < 4; ++c)
        for (int rI = 0; rI < 4; ++rI) {
            float s = 0;
            for (int k = 0; k < 4; ++k) s += a[k * 4 + rI] * b[c * 4 + k];
            r[c * 4 + rI] = s;
        }
    memcpy(out, r, sizeof r);
}

// ============================================================== colors (same as the web viewer)

const float kModuleColor[3] = {0.29f, 0.64f, 0.87f};
const float kZeroColor[3] = {0.42f, 0.48f, 0.55f};
const float kDimColor[3] = {0.30f, 0.31f, 0.34f};

void gradient(float x, float out[3]) {  // green -> yellow -> red -> purple
    static const float stops[4][3] = {{0.20f, 0.75f, 0.30f}, {0.95f, 0.85f, 0.20f}, {0.90f, 0.25f, 0.15f}, {0.55f, 0.10f, 0.45f}};
    x = std::clamp(x, 0.0f, 1.0f) * 3;
    int i = std::min(2, (int)x);
    float k = x - i;
    for (int j = 0; j < 3; ++j) out[j] = stops[i][j] + (stops[i + 1][j] - stops[i][j]) * k;
}

ImU32 toImColor(const float c[3]) { return IM_COL32((int)(c[0] * 255), (int)(c[1] * 255), (int)(c[2] * 255), 255); }

// ============================================================== state

struct Vertex { float pos[3], nrm[3], col[3], gid; };

struct State {
    // data
    std::string gameDir;
    char gameDirBuf[1024] = {};
    std::unique_ptr<PackageSet> pkgs;
    std::vector<VehicleInfo> vehicles;
    std::vector<std::string> nations;
    Vehicle vehicle;
    bool hasVehicle = false;
    MeshCache meshes;
    std::vector<ArmorGroup> groups;
    std::vector<float> groupColor;    // 3 per group
    std::string status;
    bool statusIsError = false;

    // selection / view options
    int chassis = 0, turret = 0, gun = 0;
    bool partVisible[4] = {true, true, true, true};  // Chassis, Hull, Turret, Gun
    bool edges = true, highlightPrimary = false;
    int colorMode = 0;                // 0 = thickness scale, 1 = by rank
    std::vector<float> distinctThickness;
    float maxThickness = 50;

    // vehicle list filter
    char search[64] = {};
    int nationFilter = 0;             // 0 = all
    int classFilter = 0;              // 0 = all
    std::string selectedId;
    std::string startVehicle;         // from the command line

    // gpu
    sg_pipeline meshPip = {}, linePip = {};
    sg_buffer meshBuf = {}, lineBuf = {};
    int meshVerts = 0, lineVerts = 0;
    std::vector<Vertex> cpuVerts;     // visible triangles, for picking
    std::vector<int> cpuGroup;        // group index per visible triangle
    sg_pass_action pass = {};

    // camera
    V3 target = {0, 1, 0};
    float yaw = 2.4f, pitch = 0.35f, dist = 12;
    bool dragRotate = false, dragPan = false;
    float mouseX = 0, mouseY = 0;
    int hover = -1;
} S;

const char* kParts[4] = {"Chassis", "Hull", "Turret", "Gun"};
const char* kClasses[] = {"All", "LT", "MT", "HT", "TD", "SPG"};

// ============================================================== settings (portable: next to the exe)

fs::path exeDir() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    if (n) return fs::path(std::wstring(buf, n)).parent_path();
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof buf;
    if (_NSGetExecutablePath(buf, &size) == 0) return fs::path(buf).parent_path();
#else
    std::error_code ec;
    auto p = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return p.parent_path();
#endif
    return fs::current_path();
}

fs::path settingsPath() { return exeDir() / "armor-lens.ini"; }

void loadSettings() {
    std::ifstream in(settingsPath());
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("game_dir=", 0) == 0) S.gameDir = line.substr(9);
    }
}

void saveSettings() {
    std::ofstream out(settingsPath());
    out << "game_dir=" << S.gameDir << "\n";
}

void setStatus(const std::string& s, bool error) { S.status = s; S.statusIsError = error; }

// ============================================================== model -> gpu

int partIndex(const std::string& p) {
    for (int i = 0; i < 4; ++i) if (p == kParts[i]) return i;
    return 0;
}

void recolor() {
    std::set<float> distinct;
    for (auto& g : S.groups) if (g.thickness > 0) distinct.insert(g.thickness);
    S.distinctThickness.assign(distinct.begin(), distinct.end());
    S.maxThickness = std::max(50.0f, S.distinctThickness.empty() ? 0.0f : S.distinctThickness.back());

    S.groupColor.resize(S.groups.size() * 3);
    for (size_t i = 0; i < S.groups.size(); ++i) {
        float* c = &S.groupColor[i * 3];
        const auto& g = S.groups[i];
        if (S.highlightPrimary && !g.primary) { memcpy(c, kDimColor, sizeof kDimColor); continue; }
        if (g.thickness < 0) { memcpy(c, kModuleColor, sizeof kModuleColor); continue; }
        if (g.thickness == 0) { memcpy(c, kZeroColor, sizeof kZeroColor); continue; }
        if (S.colorMode == 1) {
            size_t rank = std::lower_bound(S.distinctThickness.begin(), S.distinctThickness.end(), g.thickness) -
                          S.distinctThickness.begin();
            gradient(S.distinctThickness.size() > 1 ? (float)rank / (S.distinctThickness.size() - 1) : 0, c);
        } else {
            gradient(g.thickness / S.maxThickness, c);
        }
    }
}

void rebuildBuffers() {
    if (S.meshBuf.id) sg_destroy_buffer(S.meshBuf);
    if (S.lineBuf.id) sg_destroy_buffer(S.lineBuf);
    S.meshBuf = {}; S.lineBuf = {};
    S.cpuVerts.clear(); S.cpuGroup.clear();
    std::vector<float> lines;

    for (size_t gi = 0; gi < S.groups.size(); ++gi) {
        const auto& g = S.groups[gi];
        if (!S.partVisible[partIndex(g.part)]) continue;
        const float* c = &S.groupColor[gi * 3];
        for (size_t i = 0; i + 2 < g.vertices.size(); i += 3) {
            // Game space is left-handed (x right, y up, z forward): mirror x for a right-handed view.
            V3 p[3];
            for (int k = 0; k < 3; ++k) p[k] = {-g.vertices[i + k].x, g.vertices[i + k].y, g.vertices[i + k].z};
            V3 n = cross(p[1] - p[0], p[2] - p[0]);
            for (int k = 0; k < 3; ++k) {
                Vertex v = {{p[k].x, p[k].y, p[k].z}, {n.x, n.y, n.z}, {c[0], c[1], c[2]}, (float)gi};
                S.cpuVerts.push_back(v);
                V3 a = p[k], b = p[(k + 1) % 3];
                lines.insert(lines.end(), {a.x, a.y, a.z, b.x, b.y, b.z});
            }
            S.cpuGroup.push_back((int)gi);
        }
    }
    S.meshVerts = (int)S.cpuVerts.size();
    S.lineVerts = (int)lines.size() / 3;
    if (S.meshVerts) {
        sg_buffer_desc d = {};
        d.data = {S.cpuVerts.data(), S.cpuVerts.size() * sizeof(Vertex)};
        d.label = "mesh";
        S.meshBuf = sg_make_buffer(&d);
        sg_buffer_desc l = {};
        l.data = {lines.data(), lines.size() * sizeof(float)};
        l.label = "edges";
        S.lineBuf = sg_make_buffer(&l);
    }
}

void frameCamera() {
    V3 mn = {1e9f, 1e9f, 1e9f}, mx = {-1e9f, -1e9f, -1e9f};
    for (auto& g : S.groups)
        for (auto& v : g.vertices) {
            V3 p = {-v.x, v.y, v.z};
            mn = {std::min(mn.x, p.x), std::min(mn.y, p.y), std::min(mn.z, p.z)};
            mx = {std::max(mx.x, p.x), std::max(mx.y, p.y), std::max(mx.z, p.z)};
        }
    if (mn.x > mx.x) return;
    S.target = (mn + mx) * 0.5f;
    S.dist = std::sqrt(dot(mx - mn, mx - mn)) * 1.3f;
}

void configure(bool resetCamera) {
    S.groups = assemble(S.vehicle, S.meshes, S.chassis, S.turret, S.gun);
    S.hover = -1;
    recolor();
    rebuildBuffers();
    if (resetCamera) frameCamera();
}

// ============================================================== data loading

void openGame(const std::string& dir) {
    try {
        auto pkgs = std::make_unique<PackageSet>(dir);
        auto list = listVehicles(*pkgs);
        S.pkgs = std::move(pkgs);
        S.vehicles = std::move(list);
        S.nations.clear();
        for (auto& v : S.vehicles)
            if (std::find(S.nations.begin(), S.nations.end(), v.nation) == S.nations.end()) S.nations.push_back(v.nation);
        S.gameDir = dir;
        saveSettings();
        setStatus(std::to_string(S.vehicles.size()) + " vehicles", false);
    } catch (const std::exception& e) {
        setStatus(e.what(), true);
    }
}

void openVehicle(const std::string& id, const std::string& nation = "") {
    if (!S.pkgs) return;
    try {
        Vehicle v = loadVehicle(*S.pkgs, id, nation);
        MeshCache meshes;
        loadVehicleMeshes(*S.pkgs, v, meshes);
        S.vehicle = std::move(v);
        S.meshes = std::move(meshes);
        S.hasVehicle = true;
        S.selectedId = id;
        S.chassis = (int)S.vehicle.chassis.size() - 1;  // top modules
        S.turret = (int)S.vehicle.turrets.size() - 1;
        S.gun = (int)S.vehicle.turrets[S.turret].guns.size() - 1;
        configure(true);
        sapp_set_window_title(("armor-lens - " + S.vehicle.id).c_str());
        setStatus("", false);
    } catch (const std::exception& e) {
        setStatus(id + ": " + e.what(), true);
    }
}

// ============================================================== camera and picking

struct Camera { V3 eye, f, s, u; float mvp[16]; float t, aspect; };

Camera camera() {
    Camera c;
    float w = (float)std::max(1, sapp_width()), h = (float)std::max(1, sapp_height());
    c.eye = S.target + V3{std::cos(S.pitch) * std::sin(S.yaw), std::sin(S.pitch), std::cos(S.pitch) * std::cos(S.yaw)} * S.dist;
    c.f = normalize(S.target - c.eye);
    c.s = normalize(cross(c.f, {0, 1, 0}));
    c.u = cross(c.s, c.f);
    float view[16] = {c.s.x, c.u.x, -c.f.x, 0, c.s.y, c.u.y, -c.f.y, 0, c.s.z, c.u.z, -c.f.z, 0,
                      -dot(c.s, c.eye), -dot(c.u, c.eye), dot(c.f, c.eye), 1};
    c.aspect = w / h;
    c.t = 1.0f / std::tan(0.8f / 2);
    float n = S.dist * 0.01f, f = S.dist * 10;
    float proj[16] = {c.t / c.aspect, 0, 0, 0, 0, c.t, 0, 0, 0, 0, 0, -1, 0, 0, 0, 0};
    if (sg_query_backend() == SG_BACKEND_GLCORE) {  // clip z in [-1, 1]
        proj[10] = (f + n) / (n - f); proj[14] = 2 * f * n / (n - f);
    } else {                                        // D3D / Metal: clip z in [0, 1]
        proj[10] = f / (n - f); proj[14] = f * n / (n - f);
    }
    mul(proj, view, c.mvp);
    return c;
}

int pick(float mx, float my) {
    Camera c = camera();
    float w = (float)sapp_width(), h = (float)sapp_height();
    float nx = (mx / w * 2 - 1) / c.t * c.aspect, ny = (1 - my / h * 2) / c.t;
    V3 d = c.f + c.s * nx + c.u * ny, o = c.eye;
    float best = 1e30f;
    int bestTri = -1;
    for (size_t t = 0; t < S.cpuGroup.size(); ++t) {  // Moller-Trumbore
        const Vertex* v = &S.cpuVerts[t * 3];
        V3 p0 = {v[0].pos[0], v[0].pos[1], v[0].pos[2]};
        V3 e1 = V3{v[1].pos[0], v[1].pos[1], v[1].pos[2]} - p0, e2 = V3{v[2].pos[0], v[2].pos[1], v[2].pos[2]} - p0;
        V3 p = cross(d, e2);
        float det = dot(e1, p);
        if (std::fabs(det) < 1e-12f) continue;
        V3 s = o - p0;
        float uu = dot(s, p) / det;
        if (uu < 0 || uu > 1) continue;
        V3 q = cross(s, e1);
        float vv = dot(d, q) / det;
        if (vv < 0 || uu + vv > 1) continue;
        float dd = dot(e2, q) / det;
        if (dd > 0 && dd < best) { best = dd; bestTri = (int)t; }
    }
    return bestTri < 0 ? -1 : S.cpuGroup[bestTri];
}

// ============================================================== UI

void uiVehicles() {
    ImGui::SetNextWindowPos(ImVec2(10, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(330, 620), ImGuiCond_FirstUseEver);
    ImGui::Begin("Vehicles");

    ImGui::TextUnformatted("Game folder");
    ImGui::SetNextItemWidth(-70);
    bool enter = ImGui::InputText("##gamedir", S.gameDirBuf, sizeof S.gameDirBuf, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Open") || enter) openGame(S.gameDirBuf);
    if (!S.status.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, S.statusIsError ? IM_COL32(255, 110, 100, 255) : IM_COL32(150, 150, 150, 255));
        ImGui::TextWrapped("%s", S.status.c_str());
        ImGui::PopStyleColor();
    }
    if (S.vehicles.empty()) {
        ImGui::TextWrapped("Enter your World of Tanks folder (the one that contains res/packages) and press Open.");
        ImGui::End();
        return;
    }
    ImGui::Separator();
    ImGui::SetNextItemWidth(-1);
    ImGui::InputTextWithHint("##search", "search", S.search, sizeof S.search);
    ImGui::SetNextItemWidth(130);
    std::string nationLabel = S.nationFilter == 0 ? "All nations" : S.nations[S.nationFilter - 1];
    if (ImGui::BeginCombo("##nation", nationLabel.c_str())) {
        if (ImGui::Selectable("All nations", S.nationFilter == 0)) S.nationFilter = 0;
        for (size_t i = 0; i < S.nations.size(); ++i)
            if (ImGui::Selectable(S.nations[i].c_str(), S.nationFilter == (int)i + 1)) S.nationFilter = (int)i + 1;
        ImGui::EndCombo();
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80);
    ImGui::Combo("##class", &S.classFilter, kClasses, IM_ARRAYSIZE(kClasses));

    std::string needle = toLower(S.search);
    std::vector<const VehicleInfo*> rows;
    for (auto& v : S.vehicles) {
        if (S.nationFilter && v.nation != S.nations[S.nationFilter - 1]) continue;
        if (S.classFilter && v.cls != kClasses[S.classFilter]) continue;
        if (!needle.empty() && toLower(v.id).find(needle) == std::string::npos) continue;
        rows.push_back(&v);
    }
    if (ImGui::BeginTable("list", 4, ImGuiTableFlags_ScrollY | ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV)) {
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableSetupColumn("Tier", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Cls", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableSetupColumn("Vehicle", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Nation", ImGuiTableColumnFlags_WidthFixed);
        ImGui::TableHeadersRow();
        ImGuiListClipper clip;
        clip.Begin((int)rows.size());
        while (clip.Step())
            for (int r = clip.DisplayStart; r < clip.DisplayEnd; ++r) {
                const VehicleInfo& v = *rows[r];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(r);
                if (ImGui::Selectable(std::to_string(v.tier).c_str(), v.id == S.selectedId,
                                      ImGuiSelectableFlags_SpanAllColumns))
                    openVehicle(v.id, v.nation);
                ImGui::PopID();
                ImGui::TableNextColumn(); ImGui::TextUnformatted(v.cls.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(v.id.c_str());
                ImGui::TableNextColumn(); ImGui::TextUnformatted(v.nation.c_str());
            }
        ImGui::EndTable();
    }
    ImGui::End();
}

bool comboComponents(const char* label, int* index, const std::vector<Component>& items) {
    bool changed = false;
    if (ImGui::BeginCombo(label, items[*index].name.c_str())) {
        for (size_t i = 0; i < items.size(); ++i)
            if (ImGui::Selectable(items[i].name.c_str(), *index == (int)i)) { *index = (int)i; changed = true; }
        ImGui::EndCombo();
    }
    return changed;
}

void legendSwatch(const float c[3], const char* text) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    float s = ImGui::GetTextLineHeight();
    ImGui::GetWindowDrawList()->AddRectFilled(p, ImVec2(p.x + s, p.y + s), toImColor(c), 2);
    ImGui::Dummy(ImVec2(s, s));
    ImGui::SameLine();
    ImGui::TextUnformatted(text);
}

void uiModel() {
    if (!S.hasVehicle) return;
    ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x - 370, 10), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(360, 0), ImGuiCond_FirstUseEver);
    ImGui::Begin("Model");
    const Vehicle& v = S.vehicle;
    ImGui::Text("%s", v.id.c_str());
    ImGui::TextDisabled("%s - tier %d %s", v.nation.c_str(), v.tier, v.cls.c_str());
    ImGui::Separator();

    ImGui::SetNextItemWidth(-60);
    if (comboComponents("chassis", &S.chassis, v.chassis)) configure(false);
    ImGui::SetNextItemWidth(-60);
    if (comboComponents("turret", &S.turret, v.turrets)) {
        S.gun = (int)v.turrets[S.turret].guns.size() - 1;
        configure(false);
    }
    ImGui::SetNextItemWidth(-60);
    if (comboComponents("gun", &S.gun, v.turrets[S.turret].guns)) configure(false);
    ImGui::Separator();

    for (int i = 0; i < 4; ++i) {
        size_t tris = 0;
        for (auto& g : S.groups) if (g.part == kParts[i]) tris += g.vertices.size() / 3;
        char label[64];
        snprintf(label, sizeof label, "%s (%zu tris)", kParts[i], tris);
        if (ImGui::Checkbox(label, &S.partVisible[i])) rebuildBuffers();
    }
    ImGui::Checkbox("triangle edges", &S.edges);
    if (ImGui::Checkbox("highlight primary armor", &S.highlightPrimary)) { recolor(); rebuildBuffers(); }
    ImGui::TextUnformatted("colors");
    bool cm = ImGui::RadioButton("thickness scale", &S.colorMode, 0);
    ImGui::SameLine();
    cm |= ImGui::RadioButton("by rank", &S.colorMode, 1);
    if (cm) { recolor(); rebuildBuffers(); }

    ImGui::Separator();
    if (S.colorMode == 0) {
        ImVec2 p = ImGui::GetCursorScreenPos();
        float w = ImGui::GetContentRegionAvail().x, h = 10;
        auto* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 3; ++i) {
            float a[3], b[3];
            gradient(i / 3.0f, a);
            gradient((i + 1) / 3.0f, b);
            dl->AddRectFilledMultiColor(ImVec2(p.x + w * i / 3, p.y), ImVec2(p.x + w * (i + 1) / 3, p.y + h),
                                        toImColor(a), toImColor(b), toImColor(b), toImColor(a));
        }
        ImGui::Dummy(ImVec2(w, h));
        ImGui::TextDisabled("0");
        ImGui::SameLine(w - ImGui::CalcTextSize("000 mm").x);
        ImGui::TextDisabled("%g mm", S.maxThickness);
    } else {
        for (auto it = S.distinctThickness.rbegin(); it != S.distinctThickness.rend(); ++it) {
            float c[3];
            size_t rank = std::lower_bound(S.distinctThickness.begin(), S.distinctThickness.end(), *it) - S.distinctThickness.begin();
            gradient(S.distinctThickness.size() > 1 ? (float)rank / (S.distinctThickness.size() - 1) : 0, c);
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

void uiHover() {
    if (S.hover < 0 || ImGui::GetIO().WantCaptureMouse) return;
    const auto& g = S.groups[S.hover];
    ImGui::BeginTooltip();
    ImGui::Text("%s / %s", g.part.c_str(), g.name.c_str());
    ImGui::TextDisabled("%s", g.component.c_str());
    if (g.thickness < 0) ImGui::TextUnformatted("module (no armor value)");
    else ImGui::Text("%g mm%s", g.thickness, g.primary ? "  (primary)" : "");
    ImGui::TextDisabled("%zu triangles", g.vertices.size() / 3);
    ImGui::EndTooltip();
}

// ============================================================== sokol callbacks

void init() {
    sg_desc desc = {};
    desc.environment = sglue_environment();
    desc.logger.func = slog_func;
    sg_setup(&desc);

    simgui_desc_t sd = {};
    sd.logger.func = slog_func;
    sd.sample_count = sapp_sample_count();
    static std::string iniPath = (exeDir() / "armor-lens-layout.ini").u8string();
    sd.ini_filename = iniPath.c_str();
    simgui_setup(&sd);
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    style.WindowRounding = 6;
    style.FrameRounding = 3;
    // ImGui works in logical units; sokol_imgui maps them to the HighDPI framebuffer.
    style.FontSizeBase = 15.0f;

    sg_pipeline_desc pd = {};
    pd.shader = app::makeMeshShader();
    pd.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[1].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[2].format = SG_VERTEXFORMAT_FLOAT3;
    pd.layout.attrs[3].format = SG_VERTEXFORMAT_FLOAT;
    pd.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    pd.depth.write_enabled = true;
    pd.depth.bias = 1.0f;              // push faces back a little so edges stay visible
    pd.depth.bias_slope_scale = 1.0f;
    pd.cull_mode = SG_CULLMODE_NONE;
    pd.label = "mesh-pipeline";
    S.meshPip = sg_make_pipeline(&pd);

    sg_pipeline_desc ld = {};
    ld.shader = app::makeLineShader();
    ld.layout.attrs[0].format = SG_VERTEXFORMAT_FLOAT3;
    ld.primitive_type = SG_PRIMITIVETYPE_LINES;
    ld.depth.compare = SG_COMPAREFUNC_LESS_EQUAL;
    ld.colors[0].blend.enabled = true;
    ld.colors[0].blend.src_factor_rgb = SG_BLENDFACTOR_SRC_ALPHA;
    ld.colors[0].blend.dst_factor_rgb = SG_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    ld.label = "edge-pipeline";
    S.linePip = sg_make_pipeline(&ld);

    S.pass.colors[0].load_action = SG_LOADACTION_CLEAR;
    S.pass.colors[0].clear_value = {0.114f, 0.122f, 0.141f, 1.0f};

    if (!S.gameDir.empty()) {
        snprintf(S.gameDirBuf, sizeof S.gameDirBuf, "%s", S.gameDir.c_str());
        openGame(S.gameDir);
        if (S.pkgs && !S.startVehicle.empty()) openVehicle(S.startVehicle);
    }
}

void frame() {
    simgui_frame_desc_t fd = {sapp_width(), sapp_height(), sapp_frame_duration(), sapp_dpi_scale()};
    simgui_new_frame(&fd);
    uiVehicles();
    uiModel();
    uiHover();

    Camera cam = camera();
    app::VsParams p = {};
    memcpy(p.mvp, cam.mvp, sizeof p.mvp);
    p.params[0] = (float)S.hover;
    p.params[1] = 0.45f;
    V3 light = normalize(cam.f * -1.0f + cam.u * 0.6f + cam.s * 0.3f);
    p.light[0] = light.x; p.light[1] = light.y; p.light[2] = light.z;

    simgui_flush();  // must run outside the render pass

    sg_pass pass = {};
    pass.action = S.pass;
    pass.swapchain = sglue_swapchain();
    sg_begin_pass(&pass);
    if (S.meshVerts) {
        sg_apply_pipeline(S.meshPip);
        sg_bindings b = {};
        b.vertex_buffers[0] = S.meshBuf;
        sg_apply_bindings(&b);
        sg_range r = SG_RANGE(p);
        sg_apply_uniforms(0, &r);
        sg_draw(0, S.meshVerts, 1);
        if (S.edges) {
            sg_apply_pipeline(S.linePip);
            sg_bindings lb = {};
            lb.vertex_buffers[0] = S.lineBuf;
            sg_apply_bindings(&lb);
            sg_apply_uniforms(0, &r);
            sg_draw(0, S.lineVerts, 1);
        }
    }
    simgui_draw();
    sg_end_pass();
    sg_commit();
}

void event(const sapp_event* e) {
    if (simgui_handle_event(e) && e->type != SAPP_EVENTTYPE_MOUSE_UP) return;
    switch (e->type) {
    case SAPP_EVENTTYPE_MOUSE_DOWN:
        if (e->mouse_button == SAPP_MOUSEBUTTON_LEFT) S.dragRotate = true;
        else S.dragPan = true;
        break;
    case SAPP_EVENTTYPE_MOUSE_UP:
        S.dragRotate = S.dragPan = false;
        break;
    case SAPP_EVENTTYPE_MOUSE_MOVE: {
        float dx = e->mouse_x - S.mouseX, dy = e->mouse_y - S.mouseY;
        S.mouseX = e->mouse_x; S.mouseY = e->mouse_y;
        float dpi = sapp_dpi_scale();
        if (S.dragRotate) {
            S.yaw -= dx * 0.008f / dpi;
            S.pitch = std::clamp(S.pitch + dy * 0.008f / dpi, -1.55f, 1.55f);
        } else if (S.dragPan) {
            Camera c = camera();
            float k = S.dist * 0.0015f / dpi;
            S.target = S.target - c.s * (dx * k) + c.u * (dy * k);
        } else {
            S.hover = pick(e->mouse_x, e->mouse_y);
        }
        break;
    }
    case SAPP_EVENTTYPE_MOUSE_SCROLL:
        S.dist *= std::exp(-e->scroll_y * 0.1f);
        break;
    default:
        break;
    }
}

void cleanup() {
    simgui_shutdown();
    sg_shutdown();
}

// ============================================================== --check-all (no window)

// Windows without the "detached" console policy (older than 11 24H2) gives the app its own
// console window when it is started from Explorer. Close it if nobody else shares it.
void hideOwnConsole() {
#if defined(_WIN32)
    DWORD ids[2];
    if (GetConsoleProcessList(ids, 2) == 1) FreeConsole();
#endif
}

// Loads every vehicle of every nation and decodes all its collision models.
// Returns the process exit code: 0 if everything that exists parsed, 1 otherwise.
int checkAll(const std::string& gameDir) {
    if (gameDir.empty()) {
        fprintf(stderr, "usage: armor-lens --check-all [game dir]  (or set the folder once in the app)\n");
        return 2;
    }
    printf("armor-lens --check-all: %s\n", gameDir.c_str());
    try {
        PackageSet pkgs(gameDir);
        auto vehicles = listVehicles(pkgs);
        size_t ok = 0, missing = 0, failed = 0, tris = 0, files = 0;
        for (size_t i = 0; i < vehicles.size(); ++i) {
            const std::string& id = vehicles[i].id;
            try {
                Vehicle v = loadVehicle(pkgs, id, vehicles[i].nation);
                MeshCache meshes;
                loadVehicleMeshes(pkgs, v, meshes);
                for (auto& kv : meshes)
                    for (auto& m : kv.second) tris += m.vertices.size() / 3;
                files += meshes.size();
                ++ok;
            } catch (const std::exception& e) {
                // Some vehicles (event and test entries) ship a definition but no collision files.
                bool isMissing = std::string(e.what()).rfind("file not found in packages", 0) == 0;
                (isMissing ? missing : failed)++;
                printf("%s %-32s %s\n", isMissing ? "MISSING" : "FAILED ", id.c_str(), e.what());
            }
            if ((i + 1) % 100 == 0) { printf("  %zu / %zu\n", i + 1, vehicles.size()); fflush(stdout); }
        }
        printf("\n%zu vehicles: %zu ok, %zu without collision files, %zu failed\n", vehicles.size(), ok, missing, failed);
        printf("%zu collision files, %zu triangles decoded\n", files, tris);
        printf("%s\n", failed ? "RESULT: FAILED" : "RESULT: OK");
        fflush(stdout);
        return failed ? 1 : 0;
    } catch (const std::exception& e) {
        fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
}

}  // namespace

sapp_desc sokol_main(int argc, char* argv[]) {
    loadSettings();
    std::vector<std::string> args;
    bool check = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--check-all") check = true;
        else args.push_back(argv[i]);
    }
    if (args.size() > 0) S.gameDir = args[0];
    if (args.size() > 1) S.startVehicle = args[1];
    if (check) exit(checkAll(S.gameDir));  // runs before any window is created
    hideOwnConsole();

    sapp_desc d = {};
    d.init_cb = init;
    d.frame_cb = frame;
    d.cleanup_cb = cleanup;
    d.event_cb = event;
    d.width = 1400;
    d.height = 860;
    d.sample_count = 4;
    d.high_dpi = true;
    d.window_title = "armor-lens";
    d.logger.func = slog_func;
    return d;
}
