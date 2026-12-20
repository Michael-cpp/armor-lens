// armor-lens - World of Tanks armor collision model viewer.
//
// sokol_app (window, input) + sokol_gfx (D3D11 / Metal / OpenGL) + Dear ImGui (UI).
// Usage: armor-lens [game dir] [vehicle id]      opens the app (optionally straight into a vehicle)
//        armor-lens --check-all [game dir]       parses every vehicle and layout, prints a report
// The game directory is remembered in armor-lens.ini next to the exe.
#include <algorithm>
#include <cfloat>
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
#include "updater.h"
#include "viewer.h"
#include "window_limits.h"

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
    bool checkUpdates = true;      // look for a new release at startup (armor-lens.ini)
    Updater updater;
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

fs::path exeDir() { return exePath().parent_path(); }

fs::path settingsPath() { return exeDir() / "armor-lens.ini"; }

void loadSettings() {
    std::ifstream in(settingsPath());
    for (std::string line; std::getline(in, line);) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("game_dir=", 0) == 0) S.savedGameDir = line.substr(9);
        if (line.rfind("check_updates=", 0) == 0) S.checkUpdates = line.substr(14) != "0";
    }
}

void saveSettings() {
    std::ofstream out(settingsPath());
    out << "game_dir=" << S.savedGameDir << "\n";
    out << "check_updates=" << (S.checkUpdates ? 1 : 0) << "\n";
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
        g->text = wot::Localizer(dir, install.textFolder);
        setLanguageFor(install.language);  // the app's own labels follow the client's language
        for (auto& n : wot::clientNationOrder(*g->pkgs)) {
            bool has = std::any_of(g->vehicles.begin(), g->vehicles.end(), [&](const wot::VehicleInfo& v) { return v.nation == n; });
            if (!has) continue;
            g->nations.push_back(n);
            g->trees[n] = wot::loadNationTree(*g->pkgs, n);
        }
        if (g->nations.empty()) return tr("No vehicles found in this game folder.");
        S.ctx.textures.clear();
        S.ctx.game = std::move(g);
        S.tree.reset();
        S.fontsPending = true;
        S.savedGameDir = dir;
        saveSettings();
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

// ============================================================== setup / settings screen
// Shown before a game folder is known, so it uses no game resources: everything is drawn here,
// with ImGui's built-in font, in the colors of the game-style tech tree.

namespace ui {

const ImU32 kTextPrimary = IM_COL32(236, 232, 224, 255);
const ImU32 kTextSecondary = IM_COL32(178, 175, 171, 255);
const ImU32 kTextMuted = IM_COL32(140, 138, 134, 255);

// The built-in vector font; it has no Cyrillic, so Russian labels use the game's Warhelios.
ImFont* baseFont() {
    if (currentLanguage() != Language::English && S.ctx.fonts.ui) return S.ctx.fonts.ui;
    return ImGui::GetIO().Fonts->Fonts[0];
}

void textAt(ImDrawList* dl, float size, ImVec2 p, ImU32 col, const char* t) { dl->AddText(baseFont(), size, p, col, t); }
ImVec2 textSize(float size, const char* t) { return baseFont()->CalcTextSizeA(size, FLT_MAX, 0, t); }

// Background like the tech tree: dark blue-grey, darker edges, a faint chevron band.
void background(ImDrawList* dl, float W, float H) {
    dl->AddRectFilledMultiColor(ImVec2(0, 0), ImVec2(W, H / 2), IM_COL32(22, 25, 30, 255), IM_COL32(22, 25, 30, 255),
                                IM_COL32(31, 35, 42, 255), IM_COL32(31, 35, 42, 255));
    dl->AddRectFilledMultiColor(ImVec2(0, H / 2), ImVec2(W, H), IM_COL32(31, 35, 42, 255), IM_COL32(31, 35, 42, 255),
                                IM_COL32(20, 22, 27, 255), IM_COL32(20, 22, 27, 255));
    float cy = H * 0.55f, hh = 46;
    for (float x = -40; x < W + 60; x += 64) {
        ImVec2 pts[6] = {ImVec2(x, cy - hh), ImVec2(x + 22, cy - hh), ImVec2(x + 52, cy), ImVec2(x + 22, cy + hh),
                         ImVec2(x, cy + hh), ImVec2(x + 30, cy)};
        dl->AddConvexPolyFilled(pts, 6, IM_COL32(255, 255, 255, 5));
    }
}

void topBar(ImDrawList* dl, float W, const char* section) {
    const float h = 44;
    dl->AddRectFilled(ImVec2(0, 0), ImVec2(W, h), IM_COL32(18, 20, 24, 235));
    dl->AddLine(ImVec2(0, h), ImVec2(W, h), IM_COL32(60, 64, 70, 255));
    textAt(dl, 15, ImVec2(22, 14), IM_COL32(220, 222, 226, 255), "ARMOR-LENS");
    float x = 22 + textSize(15, "ARMOR-LENS").x + 14;
    dl->AddLine(ImVec2(x, 12), ImVec2(x, h - 12), IM_COL32(70, 74, 80, 255));
    textAt(dl, 15, ImVec2(x + 14, 14), IM_COL32(120, 124, 130, 255), section);
}

// Game-like buttons: primary is the orange-red gradient, secondary a dark outlined one.
bool button(const char* id, const char* label, ImVec2 size, bool primary, bool enabled = true) {
    ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + size.x, a.y + size.y);
    bool pressed = ImGui::InvisibleButton(id, size) && enabled;
    bool hov = enabled && ImGui::IsItemHovered(), act = enabled && ImGui::IsItemActive();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    if (primary && enabled) {
        ImU32 top = act ? IM_COL32(170, 76, 24, 255) : hov ? IM_COL32(226, 112, 42, 255) : IM_COL32(200, 94, 32, 255);
        ImU32 bot = act ? IM_COL32(120, 44, 12, 255) : hov ? IM_COL32(164, 64, 20, 255) : IM_COL32(140, 54, 16, 255);
        dl->AddRectFilledMultiColor(a, b, top, top, bot, bot);
        dl->AddLine(ImVec2(a.x + 1, a.y + 1), ImVec2(b.x - 1, a.y + 1), IM_COL32(255, 200, 150, hov ? 120 : 80));
        dl->AddRect(a, b, IM_COL32(255, 170, 110, 70), 2);
    } else if (primary) {
        dl->AddRectFilled(a, b, IM_COL32(60, 62, 66, 255), 2);
        dl->AddRect(a, b, IM_COL32(255, 255, 255, 20), 2);
    } else {
        dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, act ? 26 : hov ? 18 : 8), 2);
        dl->AddRect(a, b, IM_COL32(255, 255, 255, hov ? 70 : 40), 2);
    }
    const float fs = 15;
    ImVec2 ts = textSize(fs, label);
    ImU32 col = !enabled ? IM_COL32(130, 130, 132, 255) : primary ? IM_COL32(255, 242, 228, 255) : (hov ? kTextPrimary : IM_COL32(210, 206, 200, 255));
    textAt(dl, fs, ImVec2(a.x + (size.x - ts.x) / 2, a.y + (size.y - ts.y) / 2), col, label);
    return pressed;
}

// Single-line input in the style of the search field.
bool field(const char* id, char* buf, size_t len, float width, float height) {
    ImGui::PushFont(baseFont(), 16);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 2);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12, (height - ImGui::GetFontSize()) / 2));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(0, 0, 0, 90));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, IM_COL32(0, 0, 0, 110));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, IM_COL32(0, 0, 0, 130));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 40));
    ImGui::PushStyleColor(ImGuiCol_Text, kTextPrimary);
    ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, IM_COL32(178, 175, 171, 110));
    ImGui::SetNextItemWidth(width);
    bool enter = ImGui::InputText(id, buf, len, ImGuiInputTextFlags_EnterReturnsTrue);
    bool active = ImGui::IsItemActive(), hov = ImGui::IsItemHovered();
    if (active || hov) ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(),
                                                         IM_COL32(255, 255, 255, active ? 110 : 70), 2);
    ImGui::PopStyleColor(6);
    ImGui::PopStyleVar(3);
    ImGui::PopFont();
    return enter;
}

void label(const char* t) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    textAt(ImGui::GetWindowDrawList(), 13, p, kTextSecondary, t);
    ImGui::Dummy(ImVec2(textSize(13, t).x, 13 + 8));
}

void divider(float width) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 mid = IM_COL32(255, 255, 255, 30), edge = IM_COL32(255, 255, 255, 0);
    dl->AddRectFilledMultiColor(ImVec2(p.x, p.y), ImVec2(p.x + width / 2, p.y + 1), edge, mid, mid, edge);
    dl->AddRectFilledMultiColor(ImVec2(p.x + width / 2, p.y), ImVec2(p.x + width, p.y + 1), mid, edge, edge, mid);
    ImGui::Dummy(ImVec2(width, 1));
}

// A checkbox drawn like the field: dark box, light tick.
bool checkbox(const char* id, const char* label, bool* v) {
    const float box = 18, fs = 15;
    ImVec2 ts = textSize(fs, label);
    ImVec2 a = ImGui::GetCursorScreenPos();
    bool clicked = ImGui::InvisibleButton(id, ImVec2(box + 10 + ts.x, box + 4));
    bool hov = ImGui::IsItemHovered();
    if (clicked) *v = !*v;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 b0(a.x, a.y + 2), b1(a.x + box, a.y + 2 + box);
    dl->AddRectFilled(b0, b1, IM_COL32(0, 0, 0, 110), 2);
    dl->AddRect(b0, b1, IM_COL32(255, 255, 255, hov ? 110 : 60), 2);
    if (*v) {
        ImVec2 pts[3] = {ImVec2(b0.x + 4, b0.y + 9), ImVec2(b0.x + 8, b0.y + 13), ImVec2(b0.x + 14, b0.y + 5)};
        dl->AddPolyline(pts, 3, IM_COL32(236, 232, 224, 255), ImDrawFlags_None, 2.0f);
    }
    textAt(dl, fs, ImVec2(b1.x + 10, a.y + (box + 4 - ts.y) / 2), hov || *v ? kTextPrimary : kTextSecondary, label);
    return clicked;
}

// A status line with a colored dot.
void status(ImU32 color, const std::string& t, float width) {
    ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddCircleFilled(ImVec2(p.x + 5, p.y + 9), 4, color);
    ImGui::SetCursorScreenPos(ImVec2(p.x + 18, p.y));
    ImGui::PushFont(baseFont(), 15);
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + width - 18);
    ImGui::TextUnformatted(t.c_str());
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

}  // namespace ui

// Version, update check and installing an update.
void updatesSection(float inner) {
    ImGui::Dummy(ImVec2(0, 4));
    ui::divider(inner);
    ImGui::Dummy(ImVec2(0, 2));
    ui::label(tr("UPDATES"));
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float bh = 32, checkW = 230;
    using St = Updater::State;
    St st = S.updater.state();

    // "Version 0.1.0" and the check button on one row
    char buf[256];
    snprintf(buf, sizeof buf, tr("Version %s"), appVersion());
    ImVec2 p = ImGui::GetCursorScreenPos();
    ui::textAt(dl, 15, ImVec2(p.x, p.y + (bh - 15) / 2 - 1), ui::kTextPrimary, buf);
    ImGui::SetCursorScreenPos(ImVec2(p.x + inner - checkW, p.y));
    bool busy = st == St::Checking || st == St::Installing || st == St::Installed;
    if (ui::button("##checkupd", tr("CHECK FOR UPDATES"), ImVec2(checkW, bh), false, !busy)) S.updater.check();

    const ImU32 green = IM_COL32(126, 200, 110, 255), orange = IM_COL32(235, 160, 80, 255), red = IM_COL32(232, 96, 74, 255);
    const float abw = 170;
    switch (st) {
    case St::Idle:
        break;
    case St::Checking:
        ui::status(ui::kTextMuted, tr("Checking for updates..."), inner);
        break;
    case St::UpToDate:
        ui::status(green, tr("You have the latest version."), inner);
        break;
    case St::Available: {
        snprintf(buf, sizeof buf, tr("Version %s is available."), S.updater.latestVersion().c_str());
        ui::status(orange, buf, inner);
        if (ui::button("##install", tr("UPDATE"), ImVec2(abw, bh), true)) S.updater.install();
        ImGui::SameLine();
        if (ui::button("##notes", tr("WHAT'S NEW"), ImVec2(abw, bh), false)) openUrl(S.updater.releasePage());
        break;
    }
    case St::Installing:
        ui::status(ui::kTextMuted, tr("Downloading and checking the update..."), inner);
        break;
    case St::Installed:
        ui::status(green, tr("The update is installed. Restart the program to use it."), inner);
        if (ui::button("##restart", tr("RESTART"), ImVec2(abw, bh), true) && S.updater.restart()) sapp_request_quit();
        break;
    case St::Failed:
        ui::status(red, S.updater.error(), inner);
        if (ui::button("##releases", tr("OPEN RELEASES"), ImVec2(abw, bh), false)) openUrl(Updater::releasesPage());
        break;
    }

    // check at startup
    if (ui::checkbox("##autoupd", tr("Check for updates at startup"), &S.checkUpdates)) saveSettings();
}

void setupScreen() {
    ImGuiIO& io = ImGui::GetIO();
    if (S.checkedDir != S.dirBuf) {  // live check while typing
        S.checkedDir = S.dirBuf;
        S.check = wot::inspectGameDir(S.dirBuf);
    }
    const float W = io.DisplaySize.x, H = io.DisplaySize.y;
    ImDrawList* bg = ImGui::GetBackgroundDrawList();
    ui::background(bg, W, H);
    ui::topBar(bg, W, tr("SETTINGS"));

    const float panelW = std::min(680.0f, W - 80), pad = 32, inner = panelW - 2 * pad;
    ImGui::SetNextWindowPos(ImVec2(W / 2, (H + 44) / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(panelW, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(pad, 28));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 2);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1);
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10, 12));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(14, 16, 20, 225));
    ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(255, 255, 255, 24));
    ImGui::Begin("##setup", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                                         ImGuiWindowFlags_AlwaysAutoResize);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // title
    ImVec2 p = ImGui::GetCursorScreenPos();
    ui::textAt(dl, 28, p, ui::kTextPrimary, tr("SETTINGS"));
    ui::textAt(dl, 14, ImVec2(p.x, p.y + 42), ui::kTextMuted, tr("Armor collision model viewer"));
    ImGui::Dummy(ImVec2(inner, 42 + 16));
    ui::divider(inner);
    ImGui::Dummy(ImVec2(0, 4));

    // game folder
    ui::label(tr("GAME FOLDER"));
    const float rowH = 36, browseW = 120;
    bool enter = ui::field("##dir", S.dirBuf, sizeof S.dirBuf, inner - browseW - 10, rowH);
    ImGui::SameLine();
    if (ui::button("##browse", tr("BROWSE..."), ImVec2(browseW, rowH), false)) {
        bool available = true;
        std::string picked = pickFolder(tr("Select your game folder"), S.dirBuf, &available);
        if (!picked.empty()) snprintf(S.dirBuf, sizeof S.dirBuf, "%s", picked.c_str());
        S.pickerNote = available ? "" : tr("No folder dialog is available on this system (install zenity or kdialog). Type the path instead.");
    }
    if (!S.pickerNote.empty()) ui::status(IM_COL32(235, 180, 90, 255), S.pickerNote, inner);
    if (S.check.ok) {
        std::string game = S.check.lesta ? tr("Mir Tankov") : "World of Tanks";
        if (!S.check.realm.empty()) game += " " + S.check.realm;
        char buf[256];
        snprintf(buf, sizeof buf, tr("Found: %s"), game.c_str());
        std::string what = buf;
        if (!S.check.version.empty()) what += ", " + S.check.version;
        if (!S.check.language.empty()) {
            snprintf(buf, sizeof buf, tr("language %s"), S.check.language.c_str());
            what += std::string(", ") + buf;
        }
        ui::status(IM_COL32(126, 200, 110, 255), what, inner);
    } else if (S.dirBuf[0]) {
        ui::status(IM_COL32(232, 96, 74, 255), S.check.error, inner);
    } else {
        ui::status(ui::kTextMuted, tr("Select the folder that contains res/packages."), inner);
    }

    // detected installations
    if (!S.detected.empty()) {
        ImGui::Dummy(ImVec2(0, 2));
        ui::label(tr("FOUND ON THIS COMPUTER"));
        for (size_t i = 0; i < S.detected.size(); ++i) {
            const std::string& d = S.detected[i];
            ImVec2 a = ImGui::GetCursorScreenPos(), b(a.x + inner, a.y + 32);
            ImGui::PushID((int)i);
            bool hit = ImGui::InvisibleButton("##det", ImVec2(inner, 32));
            ImGui::PopID();
            bool hov = ImGui::IsItemHovered(), sel = d == S.dirBuf;
            if (hov || sel) dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, sel ? 16 : 10), 2);
            if (sel) dl->AddRectFilled(a, ImVec2(a.x + 3, b.y), IM_COL32(226, 112, 42, 255));
            ui::textAt(dl, 15, ImVec2(a.x + 14, a.y + 8), sel || hov ? ui::kTextPrimary : ui::kTextSecondary, d.c_str());
            if (hit) snprintf(S.dirBuf, sizeof S.dirBuf, "%s", d.c_str());
        }
    }
    if (!S.setupError.empty()) ui::status(IM_COL32(232, 96, 74, 255), S.setupError, inner);

    updatesSection(inner);

    // actions, right-aligned
    ImGui::Dummy(ImVec2(0, 4));
    ui::divider(inner);
    ImGui::Dummy(ImVec2(0, 2));
    const float bw = 150, bh = 38;
    float x = ImGui::GetCursorPosX() + inner - bw - (S.setupCanCancel ? bw + 10 : 0);
    ImGui::SetCursorPosX(x);
    bool cancel = false;
    if (S.setupCanCancel) {
        cancel = ui::button("##cancel", tr("CANCEL"), ImVec2(bw, bh), false) || ImGui::IsKeyPressed(ImGuiKey_Escape);
        ImGui::SameLine();
    }
    bool go = ui::button("##continue", tr("CONTINUE"), ImVec2(bw, bh), true, S.check.ok) || (enter && S.check.ok);
    ImGui::End();
    ImGui::PopStyleColor(2);
    ImGui::PopStyleVar(4);

    if (cancel) S.screen = Screen::Tree;
    if (go) {
        S.setupError = openGame(S.dirBuf);
        if (S.setupError.empty()) S.screen = Screen::Tree;
    }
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
    setMinimumWindowSize(750, 650);
    fitWindowToScreen(0.85f, 750, 650);  // same share of the screen on any monitor / resolution

    Updater::cleanUp();  // what an earlier update left behind
    if (S.checkUpdates) S.updater.check();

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
        if (S.updater.state() == Updater::State::Available) {
            char notice[64];
            snprintf(notice, sizeof notice, tr("Update %s"), S.updater.latestVersion().c_str());
            S.tree.updateNotice = notice;
        } else {
            S.tree.updateNotice.clear();
        }
        std::string id = S.tree.draw(S.ctx);
        if (!id.empty()) openVehicle(id);
        if (S.tree.settingsRequested) {
            S.tree.settingsRequested = false;
            enterSetup(true);
        }
        if (!S.openError.empty()) ImGui::OpenPopup(tr("Cannot open vehicle"));
        if (ImGui::BeginPopupModal(tr("Cannot open vehicle"), nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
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
    // sokol_imgui keeps the last mouse position when the cursor leaves the window; tell ImGui the
    // mouse is gone so hover states end (e.g. the premium panel rolls back down).
    if (e->type == SAPP_EVENTTYPE_MOUSE_LEAVE) ImGui::GetIO().AddMousePosEvent(-FLT_MAX, -FLT_MAX);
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

        // tech tree layouts: every nation with vehicles has one, and every node and line names a
        // known vehicle
        size_t treeNodes = 0, treeProblems = 0;
        std::vector<std::string> nations;
        for (auto& n : wot::clientNationOrder(pkgs)) {
            bool has = std::any_of(vehicles.begin(), vehicles.end(), [&](const wot::VehicleInfo& v) { return v.nation == n; });
            if (!has) continue;
            nations.push_back(n);
            wot::NationTree t = wot::loadNationTree(pkgs, n);
            if (t.research.nodes.empty()) { ++treeProblems; printf("TREE    %-8s no research tree layout\n", n.c_str()); }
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

        // the game images the app draws: a missing one without a fallback is a problem
        size_t assetMissing = 0, assetFallback = 0;
        for (auto& a : assetChecks(nations)) {
            std::vector<uint8_t> data;
            bool found = std::any_of(a.paths.begin(), a.paths.end(), [&](const std::string& p) { return pkgs.find(p, data); });
            if (found) continue;
            (a.fallback ? assetFallback : assetMissing)++;
            printf("%s %s\n", a.fallback ? "ASSET   fallback used:" : "ASSET   MISSING:", a.name.c_str());
        }
        size_t iconsMissing = 0;
        for (auto& v : vehicles) {
            std::vector<uint8_t> data;
            if (!pkgs.find(vehicleIconPath(v), data) && !pkgs.find(vehicleIconFallback(v), data)) ++iconsMissing;
        }

        printf("\n%zu vehicles: %zu ok, %zu without collision files, %zu failed\n", vehicles.size(), ok, missing, failed);
        printf("%zu collision files, %zu triangles decoded\n", files, tris);
        printf("%zu tech tree nodes, %zu problems\n", treeNodes, treeProblems);
        printf("game images: %zu missing, %zu replaced by a fallback; %zu vehicles without an icon\n", assetMissing, assetFallback, iconsMissing);
        bool bad = failed || treeProblems || assetMissing;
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
