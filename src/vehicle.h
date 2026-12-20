// Vehicle definitions (scripts/item_defs) and assembled armor models, shared by the CLI and the app.
#pragma once
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "collision.h"
#include "pkg.h"

namespace wot {

struct Shot {                            // one shell a gun fires (guns.xml shots/<shell>)
    std::string shell;                    // shell name, a key of the nation's components/shells.xml
    float piercing[2] = {0, 0};           // mm at 100 m and at 500 m
    float speed = 0, maxDistance = 0;     // m/s, m
};

struct Component {
    std::string name;                     // e.g. Turret_1_A69_T110E5
    std::string userString;               // "#usa_vehicles:..." in-game name (see Localizer), may be empty
    std::string mesh;                     // havok path (key into a MeshCache)
    std::map<std::string, float> armor;   // armor group -> mm
    std::vector<std::string> primary;     // primaryArmor groups
    std::vector<std::string> spaced;      // armor groups with vehicleDamageFactor 0 (screens, mantlets)
    std::vector<Shot> shots;              // guns only
    float position[3] = {0, 0, 0};        // chassis: hullPosition, hull: turretPosition, turret: gunPosition
    std::vector<Component> guns;          // turrets only
};

struct Vehicle {
    std::string id, nation, defPath;
    int tier = 0;
    std::string cls;                      // LT, MT, HT, TD, SPG
    std::vector<Component> chassis, turrets;
    Component hull;
};

struct VehicleInfo {                      // one row of a nation's list.xml
    std::string nation, id, cls;
    int tier = 0;
    std::string userString;               // "#usa_vehicles:A69_T110E5" (see Localizer)
    std::string shortUserString;          // shorter name used by the tech tree, may be empty
    std::string tags;                     // space-separated tags (class, premium, collectorVehicle, ...)
    bool hasTag(const std::string& t) const;
};

// All vehicles of all nations (or one nation), sorted by nation, tier, id.
std::vector<VehicleInfo> listVehicles(const PackageSet& pkgs, const std::string& nationFilter = "");

// Reads a vehicle definition: every chassis, the hull, every turret (turrets0) and its guns.
// Pass the nation (as in VehicleInfo) to skip searching all packages for the definition.
Vehicle loadVehicle(const PackageSet& pkgs, const std::string& id, const std::string& nation = "");

// Decoded armor meshes per havok path.
using MeshCache = std::map<std::string, std::vector<ArmorMesh>>;

// Loads the meshes of all components of the vehicle. `onLoad(path, meshes)` is called for each new file.
void loadVehicleMeshes(const PackageSet& pkgs, const Vehicle& v, MeshCache& cache,
                       const std::function<void(const std::string&, const std::vector<ArmorMesh>&)>& onLoad = {});

// One armor group of an assembled configuration, in vehicle space.
struct ArmorGroup {
    std::string part;          // Chassis, Hull, Turret, Gun
    std::string component;     // component name from the definition
    std::string name;          // armor_N, leftTrack, gun, surveyingDevice, ...
    float thickness = -1;      // mm, -1 if the group has no armor value (internal module)
    bool primary = false;
    bool spaced = false;       // spaced armor: absorbs the shell but takes no hit points (tracks too)
    uint32_t matKind = 0;
    std::vector<Vec3> vertices;  // 3 per triangle
};

// Places chassis -> hull -> turret -> gun like the game does and returns all their groups.
std::vector<ArmorGroup> assemble(const Vehicle& v, const MeshCache& meshes, size_t chassis, size_t turret, size_t gun);

}  // namespace wot
