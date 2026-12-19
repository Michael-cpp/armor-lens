// BigWorld "packed XML" (binary section) reader, as used by WoT item_defs.
#pragma once
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace wot {

struct XmlNode {
    std::string name;
    std::string value;  // text of this node, already converted to a string
    std::vector<std::unique_ptr<XmlNode>> children;

    const XmlNode* child(const std::string& n) const;   // first child with this name, or null
    const XmlNode* path(const std::string& p) const;    // "a/b/c"
    const XmlNode* firstChild() const { return children.empty() ? nullptr : children[0].get(); }
    std::string text() const;                           // value trimmed
    bool vec3(float out[3]) const;                      // parses "x y z"
    std::string dump(int indent = 0) const;
};

std::unique_ptr<XmlNode> parsePackedXml(const std::vector<uint8_t>& data, const std::string& rootName = "root");

}  // namespace wot
