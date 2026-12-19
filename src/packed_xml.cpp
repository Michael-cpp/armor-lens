#include "packed_xml.h"

#include <cstdio>
#include <cstring>
#include <sstream>
#include <stdexcept>

namespace wot {

namespace {

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64(const uint8_t* p, size_t n) {
    std::string s;
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        s += kB64[v >> 18 & 63];
        s += kB64[v >> 12 & 63];
        s += i + 1 < n ? kB64[v >> 6 & 63] : '=';
        s += i + 2 < n ? kB64[v & 63] : '=';
    }
    return s;
}

struct Parser {
    const std::vector<uint8_t>& d;
    std::vector<std::string> names;

    uint16_t u16(size_t p) const { check(p, 2); return uint16_t(d[p] | d[p + 1] << 8); }
    uint32_t u32(size_t p) const { check(p, 4); uint32_t v; memcpy(&v, &d[p], 4); return v; }
    void check(size_t p, size_t n) const { if (p + n > d.size()) throw std::runtime_error("packed xml: out of bounds"); }

    std::string value(int type, size_t a, size_t b) const {
        check(a, b - a);
        const uint8_t* raw = d.data() + a;
        size_t n = b - a;
        char buf[64];
        switch (type) {
        case 1: return std::string((const char*)raw, n);
        case 2: {  // little-endian signed int of 0/1/2/4/8 bytes
            int64_t v = 0;
            if (n == 1) v = (int8_t)raw[0];
            else if (n == 2) v = (int16_t)(raw[0] | raw[1] << 8);
            else if (n == 4) { int32_t t; memcpy(&t, raw, 4); v = t; }
            else if (n == 8) memcpy(&v, raw, 8);
            snprintf(buf, sizeof buf, "%lld", (long long)v);
            return buf;
        }
        case 3: {  // one or more floats
            std::string s;
            for (size_t i = 0; i + 4 <= n; i += 4) {
                float f; memcpy(&f, raw + i, 4);
                snprintf(buf, sizeof buf, "%.9g", f);
                if (!s.empty()) s += ' ';
                s += buf;
            }
            return s;
        }
        case 4: return n && raw[0] ? "true" : "false";
        case 5: return base64(raw, n);
        default: return std::string();
        }
    }

    // Reads an element starting at p into node.
    void element(size_t p, XmlNode& node) const {
        uint16_t count = u16(p); p += 2;
        uint32_t selfDesc = u32(p); p += 4;
        struct Child { uint16_t name; uint32_t desc; };
        std::vector<Child> ch(count);
        for (auto& c : ch) { c.name = u16(p); c.desc = u32(p + 2); p += 6; }
        size_t base = p;
        size_t selfEnd = selfDesc & 0x0fffffff;
        int selfType = (selfDesc >> 28) & 7;
        if (selfType != 0) node.value = value(selfType, base, base + selfEnd);
        size_t prev = selfEnd;
        for (auto& c : ch) {
            size_t end = c.desc & 0x0fffffff;
            int type = (c.desc >> 28) & 7;
            auto child = std::make_unique<XmlNode>();
            if (c.name >= names.size()) throw std::runtime_error("packed xml: bad name index");
            child->name = names[c.name];
            if (type == 0) element(base + prev, *child);
            else child->value = value(type, base + prev, base + end);
            node.children.push_back(std::move(child));
            prev = end;
        }
    }
};

}  // namespace

const XmlNode* XmlNode::child(const std::string& n) const {
    for (auto& c : children) if (c->name == n) return c.get();
    return nullptr;
}

const XmlNode* XmlNode::path(const std::string& p) const {
    const XmlNode* cur = this;
    size_t s = 0;
    while (cur && s <= p.size()) {
        size_t e = p.find('/', s);
        if (e == std::string::npos) e = p.size();
        cur = cur->child(p.substr(s, e - s));
        s = e + 1;
    }
    return cur;
}

std::string XmlNode::text() const {
    size_t a = value.find_first_not_of(" \t\r\n"), b = value.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : value.substr(a, b - a + 1);
}

bool XmlNode::vec3(float out[3]) const { return sscanf(value.c_str(), "%f %f %f", &out[0], &out[1], &out[2]) == 3; }

std::string XmlNode::dump(int indent) const {
    std::string pad(indent * 2, ' ');
    std::string s = pad + "<" + name + ">" + value;
    if (children.empty()) return s + "</" + name + ">\n";
    s += "\n";
    for (auto& c : children) s += c->dump(indent + 1);
    return s + pad + "</" + name + ">\n";
}

std::unique_ptr<XmlNode> parsePackedXml(const std::vector<uint8_t>& data, const std::string& rootName) {
    Parser ps{data, {}};
    if (data.size() < 5 || ps.u32(0) != 0x62a14e45) throw std::runtime_error("not a packed xml file");
    size_t p = 5;
    for (;;) {
        size_t e = p;
        while (e < data.size() && data[e]) ++e;
        if (e >= data.size()) throw std::runtime_error("packed xml: bad string table");
        if (e == p) { p = e + 1; break; }
        ps.names.emplace_back((const char*)&data[p], e - p);
        p = e + 1;
    }
    auto root = std::make_unique<XmlNode>();
    root->name = rootName;
    ps.element(p, *root);
    return root;
}

}  // namespace wot
