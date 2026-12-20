// The tech tree screen, laid out like the game's: nation flags on the left, a tier ruler on top,
// the research tree scrolling horizontally, and a strip below with premium and other vehicles.
#pragma once
#include <map>
#include <string>
#include <vector>

#include "context.h"

namespace app {

class TreeView {
public:
    // Draws the screen. Returns the id of a vehicle the user clicked, or "".
    std::string draw(Context& ctx);
    bool settingsRequested = false;  // the gear button (or the update notice) was clicked
    std::string updateNotice;        // e.g. "Update 0.2.0" next to the search field; "" hides it
    void reset();                    // forget per-game state (after the game folder changes)
    void selectNation(const std::string& nation);
    void focusVehicle(Context& ctx, const std::string& id);  // switch nation, scroll to it, highlight

private:
    struct StripItem { std::string id; int tier; };
    struct NationExtras {
        std::map<int, std::vector<StripItem>> premium, other;  // by tier
        int maxPremium = 0, maxOther = 0;
    };
    const NationExtras& extras(Context& ctx, const std::string& nation);

    std::string drawTopBar(Context& ctx);
    void drawSidebar(Context& ctx, float top, float bottom);
    std::string drawTree(Context& ctx, float x0, float x1, float y0, float y1, float hoverBottom);
    std::string drawStrip(Context& ctx, float x0, float x1, float y0, float y1);
    // The strip below the tree; slides up on hover to show every premium and other vehicle.
    std::string drawPanel(Context& ctx, float x0, float x1, float collapsedTop, float bottom);
    std::string drawExpanded(Context& ctx, float x0, float x1, float top, float bottom, float e);
    bool drawNode(Context& ctx, const wot::VehicleInfo& v, float cx, float cy, float rowH, bool premiumStyle);
    void drawRuler(Context& ctx, float x0, float x1, float y);

    int nation_ = 0;
    std::string pendingNation_;     // nation to switch to on the next draw
    std::map<std::string, float> scroll_, scrollTarget_;   // per nation
    std::map<std::string, NationExtras> extras_;
    float columnWidth_ = 160, viewWidth_ = 1000;
    int columns_ = 11;
    char search_[64] = {};
    std::string highlight_;
    double highlightUntil_ = 0;
    std::string hovered_;
    bool dragging_ = false;
    float panelT_ = 0;              // 0 = collapsed, 1 = expanded (animated)
    float panelTop_ = 1e9f;         // the panel's current top edge (from the last frame)
    float panelScroll_ = 0;         // vertical scroll of the expanded panel
    bool stripPopupOpen_ = false;   // a strip "+N more" list is open: keep the panel open
    std::string panelNation_;       // reset the scroll when the nation changes
};

}  // namespace app
