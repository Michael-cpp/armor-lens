// Extracts WoT armor collision meshes from a collision_client/*.havok file.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace wot {

struct Vec3 { float x, y, z; };

struct ArmorMesh {
    std::string name;                 // body name without "s_" prefix, e.g. "armor_3", "surveyingDevice"
    uint32_t matKind = 0;             // HKBodyFlagsData normalMatKind
    std::vector<Vec3> vertices;       // 3 per triangle, in part-local space
};

struct HavokStats { std::string sdk; size_t items = 0; size_t types = 0; };

// Reads the "Collision Physics Data" system: one compressed triangle mesh per armor group.
std::vector<ArmorMesh> loadArmorMeshes(const std::vector<uint8_t>& havokFile, HavokStats* stats = nullptr);

}  // namespace wot
