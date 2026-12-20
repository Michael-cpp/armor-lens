#include "vehicle.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <stdexcept>

#include "packed_xml.h"

namespace wot {

namespace {

const char* kVehicleDefs = "scripts/item_defs/vehicles/";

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

// Reads hitTester, armor and primaryArmor of a component node. `fallback` is the shared
// definition from components/*.xml, used for whatever the vehicle file leaves out.
void readComponent(const XmlNode& node, const XmlNode* fallback, Component& c) {
    c.name = node.name;
    const XmlNode* us = node.child("userString");
    if (!us && fallback) us = fallback->child("userString");
    if (us) c.userString = us->text();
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
            if (auto f = g->child("vehicleDamageFactor"); f && atof(f->text().c_str()) == 0) c.spaced.push_back(g->name);
        }
    const XmlNode* prim = node.child("primaryArmor");
    if (!prim && fallback) prim = fallback->child("primaryArmor");
    if (prim) c.primary = split(prim->text());
    const XmlNode* shots = node.child("shots");
    if (!shots && fallback) shots = fallback->child("shots");
    if (shots)
        for (auto& sn : shots->children) {
            Shot s;
            s.shell = sn->name;
            if (auto n = sn->child("piercingPower")) {
                int k = sscanf(n->text().c_str(), "%f %f", &s.piercing[0], &s.piercing[1]);
                if (k == 1) s.piercing[1] = s.piercing[0];
            }
            if (auto n = sn->child("speed")) s.speed = (float)atof(n->text().c_str());
            if (auto n = sn->child("maxDistance")) s.maxDistance = (float)atof(n->text().c_str());
            c.shots.push_back(s);
        }
}

}  // namespace

bool VehicleInfo::hasTag(const std::string& t) const {
    for (auto& w : split(tags))
        if (w == t) return true;
    return false;
}

std::vector<VehicleInfo> listVehicles(const PackageSet& pkgs, const std::string& nationFilter) {
    std::vector<VehicleInfo> rows;
    for (auto& path : pkgs.list(kVehicleDefs, "/list.xml")) {
        std::string nation = nationOf(path);
        if (!nationFilter.empty() && nation != toLower(nationFilter)) continue;
        auto list = parsePackedXml(pkgs.read(path));
        for (auto& e : list->children) {
            if (e->name.find(':') != std::string::npos) continue;  // xmlns:xmlref
            VehicleInfo r;
            r.nation = nation;
            r.id = e->name;
            r.cls = "?";
            if (auto l = e->child("level")) r.tier = atoi(l->text().c_str());
            if (auto t = e->child("tags")) { r.tags = t->text(); r.cls = vehicleClass(r.tags); }
            if (auto u = e->child("userString")) r.userString = u->text();
            if (auto u = e->child("shortUserString")) r.shortUserString = u->text();
            rows.push_back(r);
        }
    }
    std::sort(rows.begin(), rows.end(), [](const VehicleInfo& a, const VehicleInfo& b) {
        return a.nation != b.nation ? a.nation < b.nation : a.tier != b.tier ? a.tier < b.tier : a.id < b.id;
    });
    return rows;
}

Vehicle loadVehicle(const PackageSet& pkgs, const std::string& id, const std::string& nation) {
    Vehicle v;
    v.id = id;
    std::vector<uint8_t> defData;
    std::string direct = std::string(kVehicleDefs) + nation + "/" + id + ".xml";
    if (!nation.empty() && pkgs.find(direct, defData)) {
        v.defPath = toLower(direct);
    } else {
        auto defs = pkgs.list(kVehicleDefs, "/" + id + ".xml");
        if (defs.empty()) throw std::runtime_error("vehicle definition not found: " + id);
        v.defPath = defs[0];
        defData = pkgs.read(defs[0]);
    }
    v.nation = nationOf(v.defPath);
    auto xml = parsePackedXml(defData, id);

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

void loadVehicleMeshes(const PackageSet& pkgs, const Vehicle& v, MeshCache& cache,
                       const std::function<void(const std::string&, const std::vector<ArmorMesh>&)>& onLoad) {
    std::function<void(const Component&)> load = [&](const Component& c) {
        if (!cache.count(c.mesh)) {
            cache[c.mesh] = loadArmorMeshes(pkgs.read(c.mesh));
            if (onLoad) onLoad(c.mesh, cache[c.mesh]);
        }
        for (auto& g : c.guns) load(g);
    };
    load(v.hull);
    for (auto& c : v.chassis) load(c);
    for (auto& t : v.turrets) load(t);
}

std::vector<ArmorGroup> assemble(const Vehicle& v, const MeshCache& meshes, size_t ci, size_t ti, size_t gi) {
    const Component& ch = v.chassis.at(ci);
    const Component& tu = v.turrets.at(ti);
    const Component& gu = tu.guns.at(gi);
    Vec3 h{ch.position[0], ch.position[1], ch.position[2]};
    Vec3 t{h.x + v.hull.position[0], h.y + v.hull.position[1], h.z + v.hull.position[2]};
    Vec3 g{t.x + tu.position[0], t.y + tu.position[1], t.z + tu.position[2]};
    struct Part { const char* label; const Component* c; Vec3 off; };
    const Part parts[] = {{"Chassis", &ch, {0, 0, 0}}, {"Hull", &v.hull, h}, {"Turret", &tu, t}, {"Gun", &gu, g}};

    std::vector<ArmorGroup> out;
    for (auto& p : parts) {
        for (auto& m : meshes.at(p.c->mesh)) {
            ArmorGroup grp;
            grp.part = p.label;
            grp.component = p.c->name;
            grp.name = m.name;
            grp.matKind = m.matKind;
            auto a = p.c->armor.find(m.name);
            if (a != p.c->armor.end()) grp.thickness = a->second;
            grp.primary = std::find(p.c->primary.begin(), p.c->primary.end(), m.name) != p.c->primary.end();
            grp.spaced = std::find(p.c->spaced.begin(), p.c->spaced.end(), m.name) != p.c->spaced.end() ||
                         m.name == "leftTrack" || m.name == "rightTrack";
            grp.vertices = m.vertices;
            for (auto& vx : grp.vertices) { vx.x += p.off.x; vx.y += p.off.y; vx.z += p.off.z; }
            out.push_back(std::move(grp));
        }
    }
    return out;
}

}  // namespace wot
