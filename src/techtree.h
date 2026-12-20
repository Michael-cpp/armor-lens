// Tech tree layouts as the game draws them: <nation>-tree.xml (research tree) and
// <nation>-premium.xml, in gui/flash/techtree/ (Wargaming clients) or gui/techtree/ (Lesta).
// Each vehicle sits in a grid cell; the column is the tier.
#pragma once
#include <string>
#include <vector>

#include "pkg.h"

namespace wot {

struct TreeNode {
    std::string id;                  // vehicle id, e.g. A69_T110E5
    int row = 0, column = 0;         // 1-based grid cell
    std::vector<std::string> lines;  // vehicles this one unlocks (lines drawn to them)
};

struct TreeLayout {
    int rows = 0, columns = 0;
    std::vector<TreeNode> nodes;
    const TreeNode* find(const std::string& id) const;
};

struct NationTree {
    std::string nation;              // folder name: usa, germany, uk, ...
    TreeLayout research, premium;
};

// Nations in the order the game's tech tree shows them.
const std::vector<std::string>& gameNationOrder();

// gameNationOrder(), then any other nation the client's tree-shared.xml lists (e.g. intunion).
std::vector<std::string> clientNationOrder(const PackageSet& pkgs);

// Loads both layouts of a nation; a missing premium layout gives an empty one.
NationTree loadNationTree(const PackageSet& pkgs, const std::string& nation);

}  // namespace wot
