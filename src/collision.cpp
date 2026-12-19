#include "collision.h"

#include <map>
#include <stdexcept>

#include "havok_tag.h"

namespace wot {

namespace {

Vec3 rotate(const float q[4], Vec3 v) {
    // q = (x, y, z, w); v' = v + 2w(q x v) + 2 q x (q x v)
    float tx = 2 * (q[1] * v.z - q[2] * v.y), ty = 2 * (q[2] * v.x - q[0] * v.z), tz = 2 * (q[0] * v.y - q[1] * v.x);
    return {v.x + q[3] * tx + (q[1] * tz - q[2] * ty), v.y + q[3] * ty + (q[2] * tx - q[0] * tz),
            v.z + q[3] * tz + (q[0] * ty - q[1] * tx)};
}

// Decodes an hknpCompressedMeshShape (hkcdStaticMeshTree) into a triangle list.
//
// Sections carry up to 256 "packed" vertices quantized to 11/11/10 bits with a per-section
// offset+scale (codecParms), and reference "shared" vertices quantized to 21/21/22 bits over
// the whole tree's domain AABB. A primitive is 4 byte indices into the section's vertex list
// (packed first, then shared via sharedVerticesIndex): a quad, or a triangle when i2 == i3.
// Indices DE AD DE AD mark a deleted primitive.
void decodeCompressedMesh(const hk::Value& shape, std::vector<Vec3>& out) {
    hk::Value data = shape["data"].deref();
    if (!data) return;
    hk::Value tree = data["meshTree"];

    float dmin[4], dmax[4];
    tree["domain"]["min"].asFloats(dmin, 4);
    tree["domain"]["max"].asFloats(dmax, 4);
    const float sx = (dmax[0] - dmin[0]) / float((1 << 21) - 1);
    const float sy = (dmax[1] - dmin[1]) / float((1 << 21) - 1);
    const float sz = (dmax[2] - dmin[2]) / float((1 << 22) - 1);

    hk::Value sections = tree["sections"], prims = tree["primitives"], packed = tree["packedVertices"],
              shared = tree["sharedVertices"], sharedIdx = tree["sharedVerticesIndex"];

    auto sharedVertex = [&](size_t i) -> Vec3 {
        uint64_t v = shared.at(i).asUInt();
        return {dmin[0] + float(v & 0x1FFFFF) * sx, dmin[1] + float((v >> 21) & 0x1FFFFF) * sy,
                dmin[2] + float((v >> 42) & 0x3FFFFF) * sz};
    };

    for (size_t s = 0, ns = sections.arraySize(); s < ns; ++s) {
        hk::Value sec = sections.at(s);
        float cp[6];
        for (int k = 0; k < 6; ++k) cp[k] = sec["codecParms"].fixedAt(k).asFloat();
        const uint32_t firstPacked = (uint32_t)sec["firstPackedVertexIndex"].asUInt();
        const uint32_t firstShared = (uint32_t)sec["firstSharedVertexIndex"].asUInt();
        const uint32_t firstPrim = (uint32_t)sec["firstPrimitiveIndex"].asUInt();
        const uint32_t numPacked = (uint32_t)sec["numPackedVertices"].asUInt();
        const uint32_t numPrims = (uint32_t)sec["numPrimitives"].asUInt();

        auto vertex = [&](uint32_t i) -> Vec3 {
            if (i < numPacked) {
                uint32_t v = (uint32_t)packed.at(firstPacked + i).asUInt();
                return {cp[0] + float(v & 0x7FF) * cp[3], cp[1] + float((v >> 11) & 0x7FF) * cp[4],
                        cp[2] + float(v >> 22) * cp[5]};
            }
            return sharedVertex((size_t)sharedIdx.at(firstShared + i - numPacked).asUInt());
        };

        for (uint32_t p = 0; p < numPrims; ++p) {
            hk::Value idx = prims.at(firstPrim + p)["indices"];
            uint32_t i[4];
            for (int k = 0; k < 4; ++k) i[k] = (uint32_t)idx.fixedAt(k).asUInt();
            // A removed primitive is marked 0xDE 0xAD 0xDE 0xAD; it is not counted in numTriangles.
            if (i[0] == 0xDE && i[1] == 0xAD && i[2] == 0xDE && i[3] == 0xAD) continue;
            Vec3 a = vertex(i[0]), b = vertex(i[1]), c = vertex(i[2]);
            out.push_back(a); out.push_back(b); out.push_back(c);
            if (i[2] != i[3]) {
                Vec3 d = vertex(i[3]);
                out.push_back(a); out.push_back(c); out.push_back(d);
            }
        }
    }
}

}  // namespace

std::vector<ArmorMesh> loadArmorMeshes(const std::vector<uint8_t>& havokFile, HavokStats* stats) {
    hk::Tagfile tf(havokFile);
    if (stats) { stats->sdk = tf.sdkVersion(); stats->items = tf.items().size(); stats->types = tf.types().size(); }

    hk::Value root = tf.root();
    if (!root || !root.type()->isA("hkRootLevelContainer")) throw std::runtime_error("unexpected root object");
    hk::Value container = root["namedVariants"].at(0)["variant"].deref();
    if (!container) throw std::runtime_error("no resource container");

    hk::Value physics;
    std::map<std::string, uint32_t> matKinds;
    hk::Value handles = container["resourceHandles"];
    for (size_t i = 0; i < handles.arraySize(); ++i) {
        hk::Value h = handles.at(i).deref();
        std::string name = h["name"].asString();
        hk::Value obj = h["variant"].deref();
        if (name == "Collision Physics Data") physics = obj;
        else if (obj && obj.type()->isA("HKBodyFlagsData")) {
            hk::Value flags = obj["flags_"];
            for (size_t k = 0; k < flags.arraySize(); ++k)
                matKinds[flags.at(k)["name"].asString()] = (uint32_t)flags.at(k)["normalMatKind"].asUInt();
        }
    }
    if (!physics) throw std::runtime_error("no 'Collision Physics Data' in havok file");

    std::vector<ArmorMesh> result;
    hk::Value bodies = physics["bodyCinfos"];
    for (size_t b = 0; b < bodies.arraySize(); ++b) {
        hk::Value body = bodies.at(b);
        ArmorMesh mesh;
        mesh.name = body["name"].asString();
        if (mesh.name.rfind("s_", 0) == 0) mesh.name = mesh.name.substr(2);
        auto mk = matKinds.find(mesh.name);
        if (mk != matKinds.end()) mesh.matKind = mk->second;

        hk::Value shape = body["shape"].deref();
        if (!shape) continue;
        if (!shape.type()->isA("hknpCompressedMeshShape"))
            throw std::runtime_error("body " + mesh.name + ": unsupported shape " + shape.type()->name);
        decodeCompressedMesh(shape, mesh.vertices);
        if ((int64_t)mesh.vertices.size() / 3 != shape["numTriangles"].asInt())
            throw std::runtime_error("body " + mesh.name + ": triangle count mismatch");

        float pos[4], rot[4];
        body["position"].asFloats(pos, 4);
        body["orientation"].asFloats(rot, 4);
        for (Vec3& v : mesh.vertices) {
            v = rotate(rot, v);
            v.x += pos[0]; v.y += pos[1]; v.z += pos[2];
        }
        result.push_back(std::move(mesh));
    }
    return result;
}

}  // namespace wot
