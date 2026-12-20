#include "ballistics.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "packed_xml.h"

namespace wot {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kSpread = 0.25f;  // the game's +-25% penetration roll

float num(const XmlNode* n, float def = 0) { return n ? (float)atof(n->text().c_str()) : def; }

Vec3 vsub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 vcross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

}  // namespace

float Shell::piercingAt(float m) const {
    float k = std::clamp((m - 100) / 400, 0.0f, 1.0f);
    return piercing[0] + (piercing[1] - piercing[0]) * k;
}

const char* shellKindName(ShellKind k) {
    switch (k) {
    case ShellKind::AP: return "AP";
    case ShellKind::APCR: return "APCR";
    case ShellKind::HEAT: return "HEAT";
    case ShellKind::HE: return "HE";
    }
    return "?";
}

std::vector<Shell> loadShells(const PackageSet& pkgs, const std::string& nation, const Component& gun) {
    std::vector<Shell> out;
    if (gun.shots.empty()) return out;
    std::vector<uint8_t> data;
    if (!pkgs.find("scripts/item_defs/vehicles/" + nation + "/components/shells.xml", data)) return out;
    auto xml = parsePackedXml(data);
    const XmlNode* icons = xml->child("icons");
    for (auto& shot : gun.shots) {
        const XmlNode* n = xml->child(shot.shell);
        if (!n) continue;
        Shell s;
        s.name = shot.shell;
        if (auto u = n->child("userString")) s.userString = u->text();
        std::string kind = n->child("kind") ? n->child("kind")->text() : "";
        if (kind == "ARMOR_PIERCING_CR") s.kind = ShellKind::APCR;
        else if (kind == "HOLLOW_CHARGE") s.kind = ShellKind::HEAT;
        else if (kind.rfind("ARMOR_PIERCING", 0) == 0) s.kind = ShellKind::AP;
        else if (kind == "HIGH_EXPLOSIVE") s.kind = ShellKind::HE;
        else continue;  // smoke and other special shells
        std::string icon = n->child("icon") ? n->child("icon")->text() : "";
        s.premium = icon.find("premium") != std::string::npos;
        if (const XmlNode* f = icons ? icons->child(icon) : nullptr) {
            std::string file = f->text();
            s.icon = file.substr(0, file.find(' '));
        }
        s.caliber = num(n->child("caliber"));
        s.damage = num(n->path("damage/armor"));
        s.normalization = num(n->child("normalizationAngle"));
        s.ricochet = num(n->child("ricochetAngle"), 90);
        s.heatLoss = num(n->child("piercingPowerLossFactorByDistance"));
        s.piercing[0] = shot.piercing[0];
        s.piercing[1] = shot.piercing[1];
        s.speed = shot.speed;
        s.maxDistance = shot.maxDistance;
        out.push_back(s);
    }
    return out;
}

// ------------------------------------------------------------------ BVH

void TriangleBvh::build(const std::vector<Vec3>& vertices) {
    v_ = vertices;
    size_t n = v_.size() / 3;
    order_.resize(n);
    center_.resize(n);
    for (size_t i = 0; i < n; ++i) {
        order_[i] = (int)i;
        const Vec3* p = &v_[i * 3];
        center_[i] = {(p[0].x + p[1].x + p[2].x) / 3, (p[0].y + p[1].y + p[2].y) / 3, (p[0].z + p[1].z + p[2].z) / 3};
    }
    nodes_.clear();
    if (n) buildNode(0, (int)n);
}

int TriangleBvh::buildNode(int first, int count) {
    int id = (int)nodes_.size();
    nodes_.push_back({});
    Node nd;
    nd.mn = {1e30f, 1e30f, 1e30f};
    nd.mx = {-1e30f, -1e30f, -1e30f};
    Vec3 cmn = nd.mn, cmx = nd.mx;
    for (int i = first; i < first + count; ++i) {
        int t = order_[i];
        for (int k = 0; k < 3; ++k) {
            const Vec3& p = v_[t * 3 + k];
            nd.mn = {std::min(nd.mn.x, p.x), std::min(nd.mn.y, p.y), std::min(nd.mn.z, p.z)};
            nd.mx = {std::max(nd.mx.x, p.x), std::max(nd.mx.y, p.y), std::max(nd.mx.z, p.z)};
        }
        const Vec3& c = center_[t];
        cmn = {std::min(cmn.x, c.x), std::min(cmn.y, c.y), std::min(cmn.z, c.z)};
        cmx = {std::max(cmx.x, c.x), std::max(cmx.y, c.y), std::max(cmx.z, c.z)};
    }
    if (count <= 4) {
        nd.first = first;
        nd.count = count;
        nodes_[id] = nd;
        return id;
    }
    // split the longest axis of the centers at the median
    float ex = cmx.x - cmn.x, ey = cmx.y - cmn.y, ez = cmx.z - cmn.z;
    int axis = ex >= ey && ex >= ez ? 0 : ey >= ez ? 1 : 2;
    auto key = [&](int t) { const Vec3& c = center_[t]; return axis == 0 ? c.x : axis == 1 ? c.y : c.z; };
    int mid = first + count / 2;
    std::nth_element(order_.begin() + first, order_.begin() + mid, order_.begin() + first + count,
                     [&](int a, int b) { return key(a) < key(b); });
    nodes_[id] = nd;
    int l = buildNode(first, mid - first);
    int r = buildNode(mid, first + count - mid);
    nodes_[id].left = l;
    nodes_[id].right = r;
    return id;
}

void TriangleBvh::hits(Vec3 o, Vec3 d, float tMin, std::vector<RayHit>& out) const {
    out.clear();
    if (nodes_.empty()) return;
    Vec3 inv = {1 / (d.x != 0 ? d.x : 1e-30f), 1 / (d.y != 0 ? d.y : 1e-30f), 1 / (d.z != 0 ? d.z : 1e-30f)};
    int stack[128];
    int sp = 0;
    stack[sp++] = 0;
    while (sp) {
        const Node& n = nodes_[stack[--sp]];
        float t0 = tMin, t1 = 1e30f;
        const float o3[3] = {o.x, o.y, o.z}, i3[3] = {inv.x, inv.y, inv.z};
        const float mn[3] = {n.mn.x, n.mn.y, n.mn.z}, mx[3] = {n.mx.x, n.mx.y, n.mx.z};
        bool miss = false;
        for (int a = 0; a < 3 && !miss; ++a) {
            float ta = (mn[a] - o3[a]) * i3[a], tb = (mx[a] - o3[a]) * i3[a];
            if (ta > tb) std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            miss = t0 > t1 * 1.000001f + 1e-6f;
        }
        if (miss) continue;
        if (n.left < 0) {
            for (int i = n.first; i < n.first + n.count; ++i) {  // Moller-Trumbore
                int t = order_[i];
                const Vec3* p = &v_[t * 3];
                Vec3 e1 = vsub(p[1], p[0]), e2 = vsub(p[2], p[0]);
                Vec3 pv = vcross(d, e2);
                float det = vdot(e1, pv);
                if (std::fabs(det) < 1e-14f) continue;
                Vec3 s = vsub(o, p[0]);
                float u = vdot(s, pv) / det;
                if (u < 0 || u > 1) continue;
                Vec3 q = vcross(s, e1);
                float v = vdot(d, q) / det;
                if (v < 0 || u + v > 1) continue;
                float tt = vdot(e2, q) / det;
                if (tt <= tMin) continue;
                Vec3 nrm = vcross(e1, e2);
                float len = std::sqrt(vdot(nrm, nrm));
                out.push_back({tt, len > 0 ? vdot(nrm, d) / len : 0, t});
            }
        } else if (sp + 2 <= 128) {
            stack[sp++] = n.left;
            stack[sp++] = n.right;
        }
    }
    std::sort(out.begin(), out.end(), [](const RayHit& a, const RayHit& b) { return a.t < b.t; });
}

// ------------------------------------------------------------------ the shot

namespace {

// One roll of the shot: `roll` scales the nominal penetration (0.75..1.25).
Outcome simulate(const Shell& s, float penetration, const std::vector<PlateInput>& faces, float roll,
                 std::vector<Plate>* plates, int* stop) {
    float pen = penetration * roll;
    bool through = false;  // went through a plate already (HEAT then loses penetration in the air)
    float lastT = 0;
    bool any = false;
    if (plates) plates->clear();
    if (stop) *stop = -1;
    for (auto& f : faces) {
        if (f.cosine >= 0 || f.thickness <= 0) continue;  // back faces, modules and 0 mm faces don't stop the shell
        any = true;
        Plate p;
        p.t = f.t;
        p.thickness = f.thickness;
        p.spaced = f.spaced;
        p.group = f.group;
        p.angle = std::acos(std::clamp(-f.cosine, 0.0f, 1.0f)) * 180 / kPi;
        if (s.kind == ShellKind::HEAT && through && s.heatLoss > 0)
            pen *= std::max(0.0f, 1 - s.heatLoss * (f.t - lastT) * 10);  // per 10 cm of air
        bool over3 = s.caliber > 3 * f.thickness;
        float norm = s.normalization;
        if (s.kind == ShellKind::AP || s.kind == ShellKind::APCR)
            if (s.caliber > 2 * f.thickness) norm *= 1.4f * s.caliber / (2 * f.thickness);
        float a = std::max(0.0f, p.angle - norm);
        p.effective = f.thickness / std::max(0.02f, std::cos(a * kPi / 180));
        if (plates) plates->push_back(p);
        int idx = plates ? (int)plates->size() - 1 : 0;
        if (s.kind != ShellKind::HE && !over3 && p.angle >= s.ricochet) {
            if (stop) *stop = idx;
            return Outcome::Ricochet;
        }
        if (pen <= p.effective) {
            if (stop) *stop = idx;
            return p.spaced ? Outcome::NoDamage : Outcome::Blocked;
        }
        if (s.kind == ShellKind::HE) {  // explodes on the first plate
            if (stop) *stop = idx;
            return p.spaced ? Outcome::NoDamage : Outcome::Penetrates;
        }
        if (!p.spaced) {
            if (stop) *stop = idx;
            return Outcome::Penetrates;
        }
        pen -= p.effective;
        through = true;
        lastT = f.t;
    }
    (void)any;
    return Outcome::NoDamage;
}

}  // namespace

ShotResult evaluateShot(const Shell& s, float penetration, const std::vector<PlateInput>& faces) {
    ShotResult r;
    Outcome best = simulate(s, penetration, faces, 1 + kSpread, nullptr, nullptr);
    if (best == Outcome::Penetrates) {
        // the lowest roll that still penetrates (more penetration never makes it worse)
        float lo = 1 - kSpread, hi = 1 + kSpread;
        if (simulate(s, penetration, faces, lo, nullptr, nullptr) == Outcome::Penetrates) {
            hi = lo;
        } else {
            for (int i = 0; i < 14; ++i) {
                float m = (lo + hi) / 2;
                (simulate(s, penetration, faces, m, nullptr, nullptr) == Outcome::Penetrates ? hi : lo) = m;
            }
        }
        r.chance = (1 + kSpread - hi) / (2 * kSpread);
        r.chance = std::clamp(r.chance, 0.0f, 1.0f);
        r.outcome = Outcome::Penetrates;
    } else {
        r.outcome = best;
    }
    // the plates and where it stops, for the average roll (the best roll if that one fails)
    Outcome avg = simulate(s, penetration, faces, 1, &r.plates, &r.stopPlate);
    if (r.outcome == Outcome::Penetrates && avg != Outcome::Penetrates)
        simulate(s, penetration, faces, 1 + kSpread, &r.plates, &r.stopPlate);
    return r;
}

}  // namespace wot
