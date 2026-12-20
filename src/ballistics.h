// Shells and the penetration model: which shells a gun fires, a ray tracer over an assembled
// armor model, and what a shot does along a ray (ricochet, normalization, overmatch, spaced armor).
#pragma once
#include <string>
#include <vector>

#include "collision.h"
#include "pkg.h"
#include "vehicle.h"

namespace wot {

enum class ShellKind { AP, APCR, HEAT, HE };

struct Shell {
    std::string name;             // key in the nation's components/shells.xml
    std::string userString;       // "#domain:key" in-game name, may be empty
    std::string icon;             // icon file name, e.g. ARMOR_PIERCING_PREMIUM.png
    ShellKind kind = ShellKind::AP;
    bool premium = false;         // gold ammunition (icon *_premium)
    float caliber = 0;            // mm
    float damage = 0;             // hit points
    float normalization = 0;      // degrees
    float ricochet = 90;          // degrees; 90 = never
    float heatLoss = 0;           // HEAT: share of penetration lost per 10 cm after the first plate
    float piercing[2] = {0, 0};   // mm at 100 m and at 500 m
    float speed = 0, maxDistance = 0;

    float piercingAt(float meters) const;  // linear between 100 m and 500 m
};

const char* shellKindName(ShellKind k);  // "AP", "APCR", "HEAT", "HE"

// The shells a gun fires, in the gun's order. `nation` as in Vehicle::nation.
std::vector<Shell> loadShells(const PackageSet& pkgs, const std::string& nation, const Component& gun);

// ------------------------------------------------------------------ ray tracing

struct RayHit {
    float t;        // distance along the (unit) ray
    float cosine;   // cosine between the ray and the face normal: < 0 front face, > 0 back face
    int tri;        // triangle index
};

// A bounding-volume hierarchy over triangles (3 vertices each).
class TriangleBvh {
public:
    void build(const std::vector<Vec3>& vertices);
    // All triangles the ray (unit direction) crosses with t > tMin, sorted by t.
    void hits(Vec3 origin, Vec3 dir, float tMin, std::vector<RayHit>& out) const;
    bool empty() const { return nodes_.empty(); }

private:
    struct Node { Vec3 mn, mx; int left = -1, right = -1, first = 0, count = 0; };
    int buildNode(int first, int count);
    std::vector<Vec3> v_;
    std::vector<int> order_;
    std::vector<Vec3> center_;
    std::vector<Node> nodes_;
};

// ------------------------------------------------------------------ the shot

// One armor plate along a shot.
struct Plate {
    float t = 0;            // distance from the ray origin, m
    float thickness = 0;    // nominal, mm
    float angle = 0;        // impact angle from the plate normal, degrees
    float effective = 0;    // thickness the shell has to go through, mm (after normalization)
    bool spaced = false;
    int group = -1;         // caller's group index
};

enum class Outcome {
    Penetrates,     // hit points damage for at least part of the penetration spread
    Blocked,        // stopped by main armor
    Ricochet,
    NoDamage,       // stopped by spaced armor or tracks, or went through without main armor
};

struct ShotResult {
    Outcome outcome = Outcome::NoDamage;
    float chance = 0;               // 0..1, chance to penetrate with the game's +-25% spread
    std::vector<Plate> plates;      // plates the shell meets, up to where it stops (average roll)
    int stopPlate = -1;             // index in plates where the shell stops / ricochets / penetrates
};

// A face the ray crossed, as the caller knows it.
struct PlateInput {
    float t, cosine;     // as RayHit
    float thickness;     // mm, < 0 for an internal module (ignored)
    bool spaced;
    int group;
};

// What the shell does along a ray through `faces` (sorted by t). `penetration` is the nominal
// value at the firing distance. Only front faces count, as in the game.
ShotResult evaluateShot(const Shell& shell, float penetration, const std::vector<PlateInput>& faces);

}  // namespace wot
