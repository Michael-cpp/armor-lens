#include "techtree.h"

#include <algorithm>
#include <cstdlib>

#include "packed_xml.h"

namespace wot {

namespace {

TreeLayout readLayout(const XmlNode& root) {
    TreeLayout t;
    if (auto g = root.child("grid")) {
        if (auto r = g->child("rows")) t.rows = atoi(r->text().c_str());
        if (auto c = g->child("columns")) t.columns = atoi(c->text().c_str());
    }
    if (auto nodes = root.child("nodes"))
        for (auto& n : nodes->children) {
            TreeNode node;
            node.id = n->name;
            if (auto r = n->child("row")) node.row = atoi(r->text().c_str());
            if (auto c = n->child("column")) node.column = atoi(c->text().c_str());
            if (auto lines = n->child("lines"))
                for (auto& l : lines->children) node.lines.push_back(l->name);
            t.rows = std::max(t.rows, node.row);
            t.columns = std::max(t.columns, node.column);
            t.nodes.push_back(std::move(node));
        }
    return t;
}

}  // namespace

const TreeNode* TreeLayout::find(const std::string& id) const {
    for (auto& n : nodes)
        if (n.id == id) return &n;
    return nullptr;
}

const std::vector<std::string>& gameNationOrder() {
    static const std::vector<std::string> order = {"germany", "ussr",  "usa",    "france", "uk",   "china",
                                                   "japan",   "czech", "poland", "sweden", "italy"};
    return order;
}

NationTree loadNationTree(const PackageSet& pkgs, const std::string& nation) {
    NationTree t;
    t.nation = nation;
    std::vector<uint8_t> data;
    if (pkgs.find("gui/flash/techtree/" + nation + "-tree.xml", data)) t.research = readLayout(*parsePackedXml(data));
    if (pkgs.find("gui/flash/techtree/" + nation + "-premium.xml", data)) t.premium = readLayout(*parsePackedXml(data));
    return t;
}

}  // namespace wot
