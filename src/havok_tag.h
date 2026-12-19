// Reader for Havok binary tagfiles ("TAG0", SDK 2020.x as shipped with WoT).
//
// Layout: nested chunks, each with a big-endian u32 header (top 2 bits = flags,
// low 30 bits = size including the 8-byte header) and a 4-char tag:
//   TAG0 { SDKV, DATA, TYPE { TST1, TNA1, FST1, TBDY, TPAD }, INDX { ITEM, PTCH } }
// DATA holds the raw objects. ITEM is a table of (type, flags, offset, count);
// every pointer or array stored in DATA is a u32 index into that table.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace hk {

struct Type;

struct Member {
    std::string name;
    uint32_t flags = 0;
    uint32_t offset = 0;
    const Type* type = nullptr;
};

struct Type {
    int index = 0;
    std::string name;
    std::vector<std::pair<std::string, int64_t>> templateArgs;  // 't...' -> type index, 'v...' -> value
    const Type* parent = nullptr;
    // Fields may be missing on a typedef-like type; use the getters, which look up the parent chain.
    bool hasFormat = false, hasSize = false;
    uint32_t format = 0;
    const Type* subType = nullptr;
    uint32_t version = 0;
    uint32_t size = 0, alignment = 0;
    std::vector<Member> members;

    uint32_t fmt() const;
    uint32_t byteSize() const;
    const Type* sub() const;
    const Member* findMember(const std::string& n) const;  // searches base types too
    std::string fullName() const;
    bool isA(const std::string& n) const;                  // name or any parent name equals n
};

// Format kinds (low 4 bits of Type::fmt()).
enum Kind : uint32_t { kVoid = 0, kOpaque = 1, kBool = 2, kString = 3, kInt = 4, kFloat = 5, kPointer = 6, kRecord = 7, kArray = 8 };

class Tagfile;

// A view of one object (or value) inside DATA.
class Value {
public:
    Value() = default;
    Value(const Tagfile* f, const Type* t, const uint8_t* p) : f_(f), t_(t), p_(p) {}
    explicit operator bool() const { return t_ != nullptr; }
    const Type* type() const { return t_; }

    Value operator[](const std::string& field) const;  // record member (throws if missing)
    bool has(const std::string& field) const;

    int64_t asInt() const;
    uint64_t asUInt() const { return (uint64_t)asInt(); }
    float asFloat() const;
    std::string asString() const;
    void asFloats(float* out, int n) const;  // hkVector4 / hkFloat3 / T[N] of floats

    Value deref() const;                     // pointer -> pointed object (empty if null)
    size_t arraySize() const;                // hkArray / hkRelArray -> element count
    Value at(size_t i) const;                // array element
    size_t fixedSize() const;                // T[N] -> N
    Value fixedAt(size_t i) const;

private:
    uint32_t itemIndex() const;
    const Tagfile* f_ = nullptr;
    const Type* t_ = nullptr;
    const uint8_t* p_ = nullptr;
};

struct Item {
    const Type* type = nullptr;
    uint32_t flags = 0;
    uint32_t offset = 0;
    uint32_t count = 0;
};

class Tagfile {
public:
    explicit Tagfile(std::vector<uint8_t> bytes);

    const std::string& sdkVersion() const { return sdk_; }
    const std::vector<Type>& types() const { return types_; }
    const std::vector<Item>& items() const { return items_; }
    Value root() const;                       // first object item (hkRootLevelContainer)
    Value itemValue(uint32_t item, uint32_t element = 0) const;
    const Item& item(uint32_t i) const;

private:
    struct Range { size_t begin = 0, end = 0; };
    void walk(size_t begin, size_t end);
    uint64_t varint(size_t& p) const;
    std::vector<std::string> strings(const Range& r) const;

    std::vector<uint8_t> d_;
    std::string sdk_;
    Range data_, tst_, tna_, fst_, tbd_, item_;
    std::vector<Type> types_;
    std::vector<Item> items_;
};

}  // namespace hk
