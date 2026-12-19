// armor-lens - World of Tanks armor collision model extractor (prototype).
//
//   armor-lens <game dir> --list [nation]
//       Lists vehicles (all nations, or one: usa, germany, ussr, ...) with tier and class.
//
//   armor-lens <game dir> <vehicle id> [output dir] [--chassis N] [--turret N] [--gun N]
//       Loads the client collision models (collision_client/*.havok) of every chassis, hull,
//       turret and gun of the vehicle and writes:
//         <vehicle>.html  standalone WebGL viewer with module pickers (all modules embedded)
//         <vehicle>.obj   one configuration, chosen with --chassis/--turret/--gun
//                         (0-based indices as printed; default: the last = top modules)
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "collision.h"
#include "packed_xml.h"
#include "pkg.h"

using namespace wot;

namespace {

const char* kVehicleDefs = "scripts/item_defs/vehicles/";

struct Component {
    std::string name;                     // e.g. Turret_1_A69_T110E5
    std::string mesh;                     // havok path (key into the mesh cache)
    std::map<std::string, float> armor;   // armor group -> mm
    std::vector<std::string> primary;     // primaryArmor groups
    float position[3] = {0, 0, 0};        // chassis: hullPosition, hull: turretPosition, turret: gunPosition
    std::vector<Component> guns;          // turrets only
};

struct Vehicle {
    std::string id, nation, defPath;
    int tier = 0;
    std::string cls;
    std::vector<Component> chassis, turrets;
    Component hull;
};

// --------------------------------------------------------------------------- helpers

std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') o += '\\';
        o += c;
    }
    return o;
}

std::string base64(const void* data, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    const uint8_t* p = (const uint8_t*)data;
    std::string s;
    s.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        s += t[v >> 18 & 63];
        s += t[v >> 12 & 63];
        s += i + 1 < n ? t[v >> 6 & 63] : '=';
        s += i + 2 < n ? t[v & 63] : '=';
    }
    return s;
}

std::string num(float v) {
    char b[32];
    snprintf(b, sizeof b, "%g", v);
    return b;
}

std::vector<std::string> split(const std::string& s) {
    std::vector<std::string> v;
    std::istringstream in(s);
    for (std::string w; in >> w;) v.push_back(w);
    return v;
}

const char* vehicleClass(const std::string& tags) {
    for (auto& t : split(tags)) {
        if (t == "lightTank") return "LT";
        if (t == "mediumTank") return "MT";
        if (t == "heavyTank") return "HT";
        if (t == "AT-SPG") return "TD";
        if (t == "SPG") return "SPG";
    }
    return "?";
}

std::string nationOf(const std::string& defPath) {  // scripts/item_defs/vehicles/<nation>/<id>.xml
    std::string rest = defPath.substr(strlen(kVehicleDefs));
    return rest.substr(0, rest.find('/'));
}

// --------------------------------------------------------------------------- vehicle definition

// Reads hitTester, armor and primaryArmor of a component node. `fallback` is the shared
// definition from components/*.xml, used for whatever the vehicle file leaves out.
void readComponent(const XmlNode& node, const XmlNode* fallback, Component& c) {
    c.name = node.name;
    const XmlNode* hit = node.path("hitTester/collisionModelClient");
    if (!hit && fallback) hit = fallback->path("hitTester/collisionModelClient");
    if (!hit) throw std::runtime_error("component " + node.name + " has no hitTester/collisionModelClient");
    std::string p = hit->text();
    size_t dot = p.rfind('.');
    c.mesh = (dot == std::string::npos ? p : p.substr(0, dot)) + ".havok";

    const XmlNode* armor = node.child("armor");
    if (!armor && fallback) armor = fallback->child("armor");
    if (armor)
        for (auto& g : armor->children) {
            float v;
            if (sscanf(g->text().c_str(), "%f", &v) == 1) c.armor[g->name] = v;
        }
    const XmlNode* prim = node.child("primaryArmor");
    if (!prim && fallback) prim = fallback->child("primaryArmor");
    if (prim) c.primary = split(prim->text());
}

Vehicle loadVehicle(const PackageSet& pkgs, const std::string& id) {
    auto defs = pkgs.list(kVehicleDefs, "/" + id + ".xml");
    if (defs.empty()) throw std::runtime_error("vehicle definition not found: " + id);
    Vehicle v;
    v.id = id;
    v.defPath = defs[0];
    v.nation = nationOf(defs[0]);
    auto xml = parsePackedXml(pkgs.read(defs[0]), id);

    // Tier and class come from the nation's list.xml.
    std::vector<uint8_t> listData;
    if (pkgs.find(std::string(kVehicleDefs) + v.nation + "/list.xml", listData)) {
        auto list = parsePackedXml(listData);
        for (auto& e : list->children)
            if (toLower(e->name) == toLower(id)) {
                v.id = e->name;
                if (auto l = e->child("level")) v.tier = atoi(l->text().c_str());
                if (auto t = e->child("tags")) v.cls = vehicleClass(t->text());
            }
    }

    // Shared gun definitions, for guns that do not repeat everything inline.
    std::unique_ptr<XmlNode> sharedGuns;
    std::vector<uint8_t> gunsData;
    if (pkgs.find(std::string(kVehicleDefs) + v.nation + "/components/guns.xml", gunsData))
        sharedGuns = parsePackedXml(gunsData);

    const XmlNode* hull = xml->child("hull");
    const XmlNode* chassis = xml->child("chassis");
    const XmlNode* turrets = xml->child("turrets0");
    if (!hull || !chassis || !turrets) throw std::runtime_error("vehicle definition is missing hull, chassis or turrets0");

    readComponent(*hull, nullptr, v.hull);
    v.hull.name = "Hull";
    if (auto n = hull->path("turretPositions/turret")) n->vec3(v.hull.position);

    for (auto& ch : chassis->children) {
        Component c;
        readComponent(*ch, nullptr, c);
        if (auto n = ch->child("hullPosition")) n->vec3(c.position);
        v.chassis.push_back(std::move(c));
    }
    for (auto& tn : turrets->children) {
        Component t;
        readComponent(*tn, nullptr, t);
        if (auto n = tn->child("gunPosition")) n->vec3(t.position);
        if (auto guns = tn->child("guns"))
            for (auto& gn : guns->children) {
                const XmlNode* shared = sharedGuns ? sharedGuns->path("shared/" + gn->name) : nullptr;
                Component g;
                readComponent(*gn, shared, g);
                t.guns.push_back(std::move(g));
            }
        if (t.guns.empty()) throw std::runtime_error("turret " + t.name + " has no guns");
        v.turrets.push_back(std::move(t));
    }
    if (v.chassis.empty() || v.turrets.empty()) throw std::runtime_error("vehicle has no chassis or turret");
    return v;
}

// --------------------------------------------------------------------------- --list

int listVehicles(const PackageSet& pkgs, const std::string& nationFilter) {
    struct Row { std::string nation, id, cls; int tier; };
    std::vector<Row> rows;
    for (auto& path : pkgs.list(kVehicleDefs, "/list.xml")) {
        std::string nation = nationOf(path);
        if (!nationFilter.empty() && nation != toLower(nationFilter)) continue;
        auto list = parsePackedXml(pkgs.read(path));
        for (auto& e : list->children) {
            if (e->name.find(':') != std::string::npos) continue;  // xmlns:xmlref
            Row r{nation, e->name, "?", 0};
            if (auto l = e->child("level")) r.tier = atoi(l->text().c_str());
            if (auto t = e->child("tags")) r.cls = vehicleClass(t->text());
            rows.push_back(r);
        }
    }
    std::sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.nation != b.nation ? a.nation < b.nation : a.tier != b.tier ? a.tier < b.tier : a.id < b.id;
    });
    printf("%-8s %4s %-4s %s\n", "nation", "tier", "cls", "vehicle id");
    for (auto& r : rows) printf("%-8s %4d %-4s %s\n", r.nation.c_str(), r.tier, r.cls.c_str(), r.id.c_str());
    printf("%zu vehicles\n", rows.size());
    return 0;
}

// --------------------------------------------------------------------------- output

using MeshCache = std::map<std::string, std::vector<ArmorMesh>>;

void loadMeshes(const PackageSet& pkgs, const Component& c, MeshCache& cache) {
    if (!cache.count(c.mesh)) {
        HavokStats st;
        cache[c.mesh] = loadArmorMeshes(pkgs.read(c.mesh), &st);
        size_t tris = 0;
        for (auto& m : cache[c.mesh]) tris += m.vertices.size() / 3;
        printf("  %-62s %3zu groups %6zu tris\n", c.mesh.c_str(), cache[c.mesh].size(), tris);
    }
    for (auto& g : c.guns) loadMeshes(pkgs, g, cache);
}

std::string componentJson(const Component& c) {
    std::string j = "{\"name\":\"" + jsonEscape(c.name) + "\",\"mesh\":\"" + jsonEscape(c.mesh) + "\",\"armor\":{";
    bool first = true;
    for (auto& kv : c.armor) {
        j += (first ? "\"" : ",\"") + jsonEscape(kv.first) + "\":" + num(kv.second);
        first = false;
    }
    j += "},\"primary\":[";
    for (size_t i = 0; i < c.primary.size(); ++i) j += (i ? ",\"" : "\"") + jsonEscape(c.primary[i]) + "\"";
    j += "],\"position\":[" + num(c.position[0]) + "," + num(c.position[1]) + "," + num(c.position[2]) + "]";
    if (!c.guns.empty()) {
        j += ",\"guns\":[";
        for (size_t i = 0; i < c.guns.size(); ++i) j += (i ? "," : "") + componentJson(c.guns[i]);
        j += "]";
    }
    return j + "}";
}

void writeHtml(const std::string& path, const Vehicle& v, const MeshCache& meshes, const std::string& templatePath) {
    std::ifstream in(std::filesystem::u8path(templatePath), std::ios::binary);
    if (!in) throw std::runtime_error("viewer template not found: " + templatePath);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string html = ss.str();

    std::string j = "{\"vehicle\":\"" + jsonEscape(v.id) + "\",\"nation\":\"" + jsonEscape(v.nation) +
                    "\",\"tier\":" + std::to_string(v.tier) + ",\"cls\":\"" + jsonEscape(v.cls) + "\",\"meshes\":{";
    bool first = true;
    for (auto& kv : meshes) {
        j += (first ? "\"" : ",\"") + jsonEscape(kv.first) + "\":[";
        first = false;
        for (size_t i = 0; i < kv.second.size(); ++i) {
            auto& m = kv.second[i];
            j += (i ? "," : "") + std::string("{\"name\":\"") + jsonEscape(m.name) + "\",\"matKind\":" +
                 std::to_string(m.matKind) + ",\"pos\":\"" + base64(m.vertices.data(), m.vertices.size() * sizeof(Vec3)) + "\"}";
        }
        j += "]";
    }
    j += "},\"hull\":" + componentJson(v.hull) + ",\"chassis\":[";
    for (size_t i = 0; i < v.chassis.size(); ++i) j += (i ? "," : "") + componentJson(v.chassis[i]);
    j += "],\"turrets\":[";
    for (size_t i = 0; i < v.turrets.size(); ++i) j += (i ? "," : "") + componentJson(v.turrets[i]);
    j += "]}";

    const std::string marker = "/*MODEL_DATA*/null";
    size_t at = html.find(marker);
    if (at == std::string::npos) throw std::runtime_error("template has no data marker");
    html.replace(at, marker.size(), j);
    std::ofstream o(std::filesystem::u8path(path), std::ios::binary);
    o << html;
}

// Writes one configuration as OBJ and prints its armor table.
void writeObj(const std::string& path, const Vehicle& v, const MeshCache& meshes, size_t ci, size_t ti, size_t gi) {
    const Component& ch = v.chassis[ci];
    const Component& tu = v.turrets[ti];
    const Component& gu = tu.guns[gi];
    Vec3 h{ch.position[0], ch.position[1], ch.position[2]};
    Vec3 t{h.x + v.hull.position[0], h.y + v.hull.position[1], h.z + v.hull.position[2]};
    Vec3 g{t.x + tu.position[0], t.y + tu.position[1], t.z + tu.position[2]};
    struct Part { const char* label; const Component* c; Vec3 off; };
    Part parts[] = {{"Chassis", &ch, {0, 0, 0}}, {"Hull", &v.hull, h}, {"Turret", &tu, t}, {"Gun", &gu, g}};

    std::ofstream o(std::filesystem::u8path(path));
    o << "# WoT collision model exported by armor-lens: " << v.id << "\n# " << ch.name << " / " << tu.name << " / "
      << gu.name << "\n";
    printf("\nOBJ configuration: %s / %s / %s\n%-8s %-18s %10s %8s %6s\n", ch.name.c_str(), tu.name.c_str(),
           gu.name.c_str(), "part", "group", "thickness", "primary", "tris");
    size_t base = 1, total = 0;
    char buf[128];
    for (auto& p : parts) {
        for (auto& m : meshes.at(p.c->mesh)) {
            auto a = p.c->armor.find(m.name);
            bool prim = std::find(p.c->primary.begin(), p.c->primary.end(), m.name) != p.c->primary.end();
            o << "g " << p.label << "_" << m.name << "\n";
            if (a != p.c->armor.end()) o << "# thickness " << a->second << " mm" << (prim ? " (primary)" : "") << "\n";
            for (auto& vx : m.vertices) {
                snprintf(buf, sizeof buf, "v %.6f %.6f %.6f\n", vx.x + p.off.x, vx.y + p.off.y, vx.z + p.off.z);
                o << buf;
            }
            for (size_t i = 0; i < m.vertices.size(); i += 3)
                o << "f " << base + i << " " << base + i + 1 << " " << base + i + 2 << "\n";
            base += m.vertices.size();
            total += m.vertices.size() / 3;
            char th[32] = "-";
            if (a != p.c->armor.end()) snprintf(th, sizeof th, "%.1f mm", a->second);
            printf("%-8s %-18s %10s %8s %6zu\n", p.label, m.name.c_str(), th, prim ? "yes" : "", m.vertices.size() / 3);
        }
    }
    printf("%zu triangles\n", total);
}

size_t pickIndex(const char* arg, size_t count, const char* what) {
    if (!arg) return count - 1;
    int i = atoi(arg);
    if (i < 0 || (size_t)i >= count)
        throw std::runtime_error(std::string("--") + what + " must be 0.." + std::to_string(count - 1));
    return (size_t)i;
}

}  // namespace

int main(int argc, char** argv) {
    std::vector<std::string> pos;
    const char *chassisArg = nullptr, *turretArg = nullptr, *gunArg = nullptr;
    bool list = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--list") list = true;
        else if (a == "--chassis" && i + 1 < argc) chassisArg = argv[++i];
        else if (a == "--turret" && i + 1 < argc) turretArg = argv[++i];
        else if (a == "--gun" && i + 1 < argc) gunArg = argv[++i];
        else pos.push_back(a);
    }
    if (pos.empty() || (!list && pos.size() < 2)) {
        fprintf(stderr,
                "usage: armor-lens <game dir> --list [nation]\n"
                "       armor-lens <game dir> <vehicle id> [output dir] [--chassis N] [--turret N] [--gun N]\n");
        return 2;
    }
    namespace fs = std::filesystem;
    try {
        PackageSet pkgs(pos[0]);
        if (list) return listVehicles(pkgs, pos.size() > 1 ? pos[1] : "");

        const std::string outDir = pos.size() > 2 ? pos[2] : ".";
        Vehicle v = loadVehicle(pkgs, pos[1]);
        printf("%s  (%s, tier %d %s)  %s\n", v.id.c_str(), v.nation.c_str(), v.tier, v.cls.c_str(), v.defPath.c_str());
        for (size_t i = 0; i < v.chassis.size(); ++i) printf("  chassis %zu: %s\n", i, v.chassis[i].name.c_str());
        for (size_t i = 0; i < v.turrets.size(); ++i) {
            printf("  turret  %zu: %s\n", i, v.turrets[i].name.c_str());
            for (size_t k = 0; k < v.turrets[i].guns.size(); ++k)
                printf("    gun   %zu: %s\n", k, v.turrets[i].guns[k].name.c_str());
        }

        printf("Collision models:\n");
        MeshCache meshes;
        loadMeshes(pkgs, v.hull, meshes);
        for (auto& c : v.chassis) loadMeshes(pkgs, c, meshes);
        for (auto& t : v.turrets) loadMeshes(pkgs, t, meshes);

        size_t ci = pickIndex(chassisArg, v.chassis.size(), "chassis");
        size_t ti = pickIndex(turretArg, v.turrets.size(), "turret");
        size_t gi = pickIndex(gunArg, v.turrets[ti].guns.size(), "gun");

        fs::create_directories(fs::u8path(outDir));
        std::string obj = (fs::u8path(outDir) / (v.id + ".obj")).u8string();
        std::string html = (fs::u8path(outDir) / (v.id + ".html")).u8string();
        writeObj(obj, v, meshes, ci, ti, gi);

        fs::path exeDir = fs::absolute(fs::u8path(argv[0])).parent_path();
        fs::path tmpl = exeDir / "viewer_template.html";
        if (!fs::exists(tmpl)) tmpl = exeDir.parent_path() / "viewer" / "viewer_template.html";
        writeHtml(html, v, meshes, tmpl.u8string());
        printf("\nWrote %s\nWrote %s\n", obj.c_str(), html.c_str());
    } catch (const std::exception& e) {
        fprintf(stderr, "error: %s\n", e.what());
        return 1;
    }
    return 0;
}
