// armor-lens - World of Tanks armor collision model viewer.
//
// sokol_app (window, input) + sokol_gfx (D3D11 / Metal / OpenGL) + Dear ImGui (UI).
// Usage: armor-lens [game dir] [vehicle id]      opens the app (optionally straight into a vehicle)
//        armor-lens --check-all [game dir]       parses every vehicle and layout, prints a report
// The game directory is remembered in armor-lens.ini next to the exe.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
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

#include "context.h"
#include "folder_picker.h"
#include "icon_data.h"
#include "tree_view.h"
#include "viewer.h"

namespace fs = std::filesystem;
using namespace app;

namespace {

enum class Screen { Setup, Tree, Viewer };

struct State {
    Context ctx;
    TreeView tree;
    Viewer viewer;
    Screen screen = Screen::Setup;
    std::string savedGameDir;      // from armor-lens.ini or the command line
    std::string startVehicle;      // from the command line
    bool fontsPending = false;     // load the game fonts before the next frame
    std::vector<std::string> fontData;  // TTF bytes, alive as long as the font atlas

    // setup screen
    char dirBuf[1024] = {};
    std::string checkedDir;
    wot::GameInstall check;
    std::vector<std::string> detected;
    bool setupCanCancel = false;
    std::string setupError;
    std::string pickerNote;

    std::string openError;         // a vehicle that could not be opened
} S;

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
        if (line.rfind("game_dir=", 0) == 0) S.savedGameDir = line.substr(9);
    }
}

void saveSettings(const std::string& gameDir) {
    std::ofstream out(settingsPath());
    out << "game_dir=" << gameDir << "\n";
}

// ============================================================== opening the game

// Indexes the packages and reads vehicles, layouts and names. Returns "" or an error.
std::string openGame(const std::string& dir) {
    wot::GameInstall install = wot::inspectGameDir(dir);
    if (!install.ok) return install.error;
    try {
        auto g = std::make_unique<Game>();
        g->dir = dir;
        g->install = install;
        g->pkgs = std::make_unique<wot::PackageSet>(dir);
        g->vehicles = wot::listVehicles(*g->pkgs);
        for (auto& v : g->vehicles) g->byId[v.id] = &v;
        g->text = wot::Localizer(dir);
        for (auto& n : wot::gameNationOrder()) {
            bool has = std::any_of(g->vehicles.begin(), g->vehicles.end(), [&](const wot::VehicleInfo& v) { return v.nation == n; });
            if (!has) continue;
            g->nations.push_back(n);
            g->trees[n] = wot::loadNationTree(*g->pkgs, n);
        }
        if (g->nations.empty()) return "No vehicles found in this game folder.";
        S.ctx.textures.clear();
        S.ctx.game = std::move(g);
        S.tree.reset();
        S.fontsPending = true;
        S.savedGameDir = dir;
        saveSettings(dir);
        return "";
    } catch (const std::exception& e) {
        return e.what();
    }
}

// Game fonts from the packages (Warhelios, PF DIN Max). Runs between frames.
void loadGameFonts() {
    S.fontsPending = false;
    if (!S.ctx.game) return;
    ImGuiIO& io = ImGui::GetIO();
    auto add = [&](const char* path, ImFont* fallback) -> ImFont* {
        std::vector<uint8_t> data;
        if (!S.ctx.game->pkgs->find(path, data)) return fallback;
        S.fontData.emplace_back(data.begin(), data.end());
        std::string& keep = S.fontData.back();
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        ImFont* f = io.Fonts->AddFontFromMemoryTTF(keep.data(), (int)keep.size(), 15.0f, &cfg);
        return f ? f : fallback;
    };
    ImFont* base = io.Fonts->Fonts.empty() ? nullptr : io.Fonts->Fonts[0];
    S.ctx.fonts.ui = add("gui/gameface/fonts/Warhelios-Regular.ttf", base);
    S.ctx.fonts.bold = add("gui/gameface/fonts/Warhelios-Bold.ttf", S.ctx.fonts.ui);
    S.ctx.fonts.title = add("gui/gameface/fonts/pfdinmax/PFDINMax-CompressedBold.ttf", S.ctx.fonts.bold);
    io.FontDefault = S.ctx.fonts.ui;
}

void enterSetup(bool canCancel) {
    S.screen = Screen::Setup;
    S.setupCanCancel = canCancel;
    S.setupError.clear();
    S.pickerNote.clear();
    S.detected = wot::detectGameDirs();
    std::string start = !S.savedGameDir.empty() ? S.savedGameDir : (S.detected.empty() ? "" : S.detected[0]);
    snprintf(S.dirBuf, sizeof S.dirBuf, "%s", start.c_str());
    S.checkedDir = "\x01";  // force a check
}

void openVehicle(const std::string& id) {
    std::string err = S.viewer.open(S.ctx, id);
    if (err.empty()) S.screen = Screen::Viewer;
    else S.openError = S.ctx.game->displayName(id, false) + ":\n" + err;
}

// ============================================================== setup screen

void setupScreen() {
    ImGuiIO& io = ImGui::GetIO();
    if (S.checkedDir != S.dirBuf) {  // live check while typing
        S.checkedDir = S.dirBuf;
        S.check = wot::inspectGameDir(S.dirBuf);
    }
    const float w = 640;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(w, 0));
    ImGui::Begin("##setup", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                         ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::PushFont(nullptr, 26);
    ImGui::TextUnformatted("armor-lens");
    ImGui::PopFont();
    ImGui::TextDisabled("World of Tanks armor collision model viewer");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::TextUnformatted("Select your World of Tanks folder");
    ImGui::SetNextItemWidth(-110);
    bool enter = ImGui::InputText("##dir", S.dirBuf, sizeof S.dirBuf, ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if (ImGui::Button("Browse...", ImVec2(-1, 0))) {
        bool available = true;
        std::string picked = pickFolder("Select your World of Tanks folder", S.dirBuf, &available);
        if (!picked.empty()) snprintf(S.dirBuf, sizeof S.dirBuf, "%s", picked.c_str());
        S.pickerNote = available ? "" : "No folder dialog is available on this system (install zenity or kdialog). Type the path instead.";
    }
    if (!S.pickerNote.empty()) ImGui::TextColored(ImVec4(1, 0.75f, 0.4f, 1), "%s", S.pickerNote.c_str());

    if (S.check.ok) {
        std::string what = "World of Tanks";
        if (!S.check.realm.empty()) what += " " + S.check.realm;
        if (!S.check.version.empty()) what += ", " + S.check.version;
        if (!S.check.language.empty()) what += ", language " + S.check.language;
        ImGui::TextColored(ImVec4(0.45f, 0.85f, 0.45f, 1), "Found: %s", what.c_str());
    } else if (S.dirBuf[0]) {
        ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "%s", S.check.error.c_str());
    }

    if (!S.detected.empty()) {
        ImGui::Spacing();
        ImGui::TextDisabled("Found on this computer:");
        for (auto& d : S.detected)
            if (ImGui::Selectable(d.c_str(), d == S.dirBuf)) snprintf(S.dirBuf, sizeof S.dirBuf, "%s", d.c_str());
    }
    if (!S.setupError.empty()) ImGui::TextColored(ImVec4(1, 0.45f, 0.4f, 1), "%s", S.setupError.c_str());

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::BeginDisabled(!S.check.ok);
    bool go = ImGui::Button("Continue", ImVec2(140, 0)) || (enter && S.check.ok);
    ImGui::EndDisabled();
    if (S.setupCanCancel) {
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) S.screen = Screen::Tree;
    }
    if (go) {
        S.setupError = openGame(S.dirBuf);
        if (S.setupError.empty()) S.screen = Screen::Tree;
    }
    ImGui::End();
}

// ============================================================== sokol callbacks

void init() {
    sg_desc desc = {};
    desc.environment = sglue_environment();
    desc.logger.func = slog_func;
    desc.image_pool_size = 8192;  // one texture per vehicle icon; the default (128) is far too small
    desc.view_pool_size = 8192;
    sg_setup(&desc);

    simgui_desc_t sd = {};
    sd.logger.func = slog_func;
    sd.sample_count = sapp_sample_count();
    sd.no_default_font = true;
    static std::string iniPath = (exeDir() / "armor-lens-layout.ini").u8string();
    sd.ini_filename = iniPath.c_str();
    simgui_setup(&sd);
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg;
    io.Fonts->AddFontDefaultVector(&cfg);
    ImGuiStyle& style = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    style.WindowRounding = 6;
    style.FrameRounding = 3;
    style.PopupRounding = 4;
    style.FontSizeBase = 15.0f;  // ImGui works in logical units; sokol_imgui maps them to the framebuffer
    style.Colors[ImGuiCol_WindowBg] = ImVec4(0.09f, 0.10f, 0.12f, 0.94f);
    style.Colors[ImGuiCol_PopupBg] = ImVec4(0.09f, 0.10f, 0.12f, 0.97f);

    S.viewer.init();

    std::string err = S.savedGameDir.empty() ? "no folder" : openGame(S.savedGameDir);
    if (err.empty()) {
        S.screen = Screen::Tree;
        if (!S.startVehicle.empty()) {
            S.tree.focusVehicle(S.ctx, S.startVehicle);
            openVehicle(S.startVehicle);
        }
    } else {
        enterSetup(false);
    }
}

void frame() {
    if (S.fontsPending) loadGameFonts();
    simgui_frame_desc_t fd = {sapp_width(), sapp_height(), sapp_frame_duration(), sapp_dpi_scale()};
    simgui_new_frame(&fd);

    switch (S.screen) {
    case Screen::Setup:
        setupScreen();
        break;
    case Screen::Tree: {
        std::string id = S.tree.draw(S.ctx);
        if (!id.empty()) openVehicle(id);
        if (S.tree.settingsRequested) {
            S.tree.settingsRequested = false;
            enterSetup(true);
        }
        if (!S.openError.empty()) ImGui::OpenPopup("Cannot open vehicle");
        if (ImGui::BeginPopupModal("Cannot open vehicle", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
            ImGui::TextUnformatted(S.openError.c_str());
            if (ImGui::Button("OK", ImVec2(100, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                S.openError.clear();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        break;
    }
    case Screen::Viewer:
        if (S.viewer.ui(S.ctx)) {
            S.tree.focusVehicle(S.ctx, S.viewer.vehicleId());
            S.screen = Screen::Tree;
        }
        break;
    }

    simgui_flush();  // must run outside the render pass
    sg_pass pass = {};
    pass.action.colors[0].load_action = SG_LOADACTION_CLEAR;
    pass.action.colors[0].clear_value = {0.114f, 0.122f, 0.141f, 1.0f};
    pass.swapchain = sglue_swapchain();
    sg_begin_pass(&pass);
    if (S.screen == Screen::Viewer) S.viewer.render();
    simgui_draw();
    sg_end_pass();
    sg_commit();
}

void event(const sapp_event* e) {
    simgui_handle_event(e);
    if (S.screen == Screen::Viewer) S.viewer.event(e, ImGui::GetIO().WantCaptureMouse);
}

void cleanup() {
    S.viewer.shutdown();
    S.ctx.textures.clear();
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

// Loads every vehicle and tech tree layout and decodes all collision models.
// Returns the process exit code: 0 if everything that exists parsed, 1 otherwise.
int checkAll(const std::string& gameDir) {
    if (gameDir.empty()) {
        fprintf(stderr, "usage: armor-lens --check-all [game dir]  (or set the folder once in the app)\n");
        return 2;
    }
    printf("armor-lens --check-all: %s\n", gameDir.c_str());
    try {
        wot::PackageSet pkgs(gameDir);
        auto vehicles = wot::listVehicles(pkgs);
        size_t ok = 0, missing = 0, failed = 0, tris = 0, files = 0;
        for (size_t i = 0; i < vehicles.size(); ++i) {
            const std::string& id = vehicles[i].id;
            try {
                wot::Vehicle v = wot::loadVehicle(pkgs, id, vehicles[i].nation);
                wot::MeshCache meshes;
                wot::loadVehicleMeshes(pkgs, v, meshes);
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

        // tech tree layouts: every node and line must name a known vehicle
        size_t treeNodes = 0, treeProblems = 0;
        for (auto& n : wot::gameNationOrder()) {
            wot::NationTree t = wot::loadNationTree(pkgs, n);
            for (const wot::TreeLayout* l : {&t.research, &t.premium})
                for (auto& node : l->nodes) {
                    ++treeNodes;
                    auto known = [&](const std::string& id) {
                        return std::any_of(vehicles.begin(), vehicles.end(), [&](const wot::VehicleInfo& v) { return v.id == id; });
                    };
                    if (!known(node.id)) { ++treeProblems; printf("TREE    %-8s unknown vehicle %s\n", n.c_str(), node.id.c_str()); }
                    for (auto& c : node.lines)
                        if (!t.research.find(c)) { ++treeProblems; printf("TREE    %-8s %s -> missing node %s\n", n.c_str(), node.id.c_str(), c.c_str()); }
                }
        }

        printf("\n%zu vehicles: %zu ok, %zu without collision files, %zu failed\n", vehicles.size(), ok, missing, failed);
        printf("%zu collision files, %zu triangles decoded\n", files, tris);
        printf("%zu tech tree nodes, %zu problems\n", treeNodes, treeProblems);
        bool bad = failed || treeProblems;
        printf("%s\n", bad ? "RESULT: FAILED" : "RESULT: OK");
        fflush(stdout);
        return bad ? 1 : 0;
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
    if (args.size() > 0) S.savedGameDir = args[0];
    if (args.size() > 1) S.startVehicle = args[1];
    if (check) exit(checkAll(S.savedGameDir));  // runs before any window is created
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

    // window / taskbar / dock icon, decoded from the embedded PNGs
    static std::vector<unsigned char> iconPixels[SAPP_MAX_ICONIMAGES];
    int n = 0;
    for (const auto& icon : kIconPngs) {
        int w = 0, h = 0;
        if (n >= SAPP_MAX_ICONIMAGES || !decodePng(icon.data, icon.size, iconPixels[n], w, h)) continue;
        d.icon.images[n].width = w;
        d.icon.images[n].height = h;
        d.icon.images[n].pixels = {iconPixels[n].data(), iconPixels[n].size()};
        ++n;
    }
    d.icon.sokol_default = n == 0;
    return d;
}
