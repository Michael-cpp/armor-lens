#include "havok_tag.h"

#include <cstring>
#include <stdexcept>

namespace hk {

// ---------------------------------------------------------------- Type

uint32_t Type::fmt() const {
    for (const Type* t = this; t; t = t->parent) if (t->hasFormat) return t->format;
    return 0;
}
uint32_t Type::byteSize() const {
    for (const Type* t = this; t; t = t->parent) if (t->hasSize) return t->size;
    return 0;
}
const Type* Type::sub() const {
    for (const Type* t = this; t; t = t->parent) if (t->subType) return t->subType;
    return nullptr;
}
const Member* Type::findMember(const std::string& n) const {
    for (const Type* t = this; t; t = t->parent)
        for (auto& m : t->members) if (m.name == n) return &m;
    return nullptr;
}
bool Type::isA(const std::string& n) const {
    for (const Type* t = this; t; t = t->parent) if (t->name == n) return true;
    return false;
}
std::string Type::fullName() const { return name; }

// ---------------------------------------------------------------- Tagfile

static uint32_t be32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }

Tagfile::Tagfile(std::vector<uint8_t> bytes) : d_(std::move(bytes)) {
    if (d_.size() < 8 || memcmp(&d_[4], "TAG0", 4) != 0) throw std::runtime_error("not a Havok tagfile (TAG0)");
    walk(0, d_.size());
    if (!data_.end || !tna_.end || !tbd_.end || !item_.end) throw std::runtime_error("tagfile: missing sections");

    auto typeNames = strings(tst_);
    auto fieldNames = strings(fst_);
    auto str = [](const std::vector<std::string>& v, uint64_t i) -> const std::string& {
        if (i >= v.size()) throw std::runtime_error("tagfile: bad string index");
        return v[(size_t)i];
    };

    // TNA1: type count, then for each type (from index 1): name, template args.
    size_t p = tna_.begin;
    uint64_t n = varint(p);
    types_.resize((size_t)n);
    for (size_t i = 0; i < types_.size(); ++i) types_[i].index = (int)i;
    auto typeAt = [&](uint64_t i) -> const Type* {
        if (i == 0) return nullptr;
        if (i >= types_.size()) throw std::runtime_error("tagfile: bad type index");
        return &types_[(size_t)i];
    };
    for (size_t i = 1; i < types_.size(); ++i) {
        Type& t = types_[i];
        t.name = str(typeNames, varint(p));
        uint64_t nt = varint(p);
        for (uint64_t k = 0; k < nt; ++k) {
            std::string a = str(typeNames, varint(p));
            int64_t v = (int64_t)varint(p);
            t.templateArgs.emplace_back(a, v);
        }
    }

    // TBDY: per-type bodies, in any order; each starts with its type index.
    p = tbd_.begin;
    while (p < tbd_.end) {
        uint64_t ti = varint(p);
        if (ti == 0) continue;
        if (ti >= types_.size()) throw std::runtime_error("tagfile: bad TBDY type index");
        Type& t = types_[(size_t)ti];
        t.parent = typeAt(varint(p));
        uint64_t flags = varint(p);
        if (flags & 0x01) { t.hasFormat = true; t.format = (uint32_t)varint(p); }
        if (flags & 0x02) t.subType = typeAt(varint(p));
        if (flags & 0x04) t.version = (uint32_t)varint(p);
        if (flags & 0x08) { t.hasSize = true; t.size = (uint32_t)varint(p); t.alignment = (uint32_t)varint(p); }
        if (flags & 0x10) varint(p);  // abstract / interface flags
        if (flags & 0x20) {
            uint64_t mc = varint(p) & 0xffff;
            for (uint64_t k = 0; k < mc; ++k) {
                Member m;
                m.name = str(fieldNames, varint(p));
                m.flags = (uint32_t)varint(p);
                m.offset = (uint32_t)varint(p);
                m.type = typeAt(varint(p));
                t.members.push_back(std::move(m));
            }
        }
        if (flags & 0x40) {
            uint64_t ic = varint(p);
            for (uint64_t k = 0; k < ic; ++k) { varint(p); varint(p); }
        }
        if (flags & 0x80) varint(p);  // attribute string
    }

    // ITEM: 12-byte records.
    for (size_t o = item_.begin; o + 12 <= item_.end; o += 12) {
        uint32_t f, off, cnt;
        memcpy(&f, &d_[o], 4); memcpy(&off, &d_[o + 4], 4); memcpy(&cnt, &d_[o + 8], 4);
        Item it;
        it.type = typeAt(f & 0xffffff);
        it.flags = f >> 24;
        it.offset = off;
        it.count = cnt;
        items_.push_back(it);
    }
}

void Tagfile::walk(size_t begin, size_t end) {
    size_t off = begin;
    while (off + 8 <= end) {
        uint32_t h = be32(&d_[off]);
        size_t size = h & 0x3fffffff;
        if (size < 8 || off + size > end) throw std::runtime_error("tagfile: bad chunk size");
        std::string tag((const char*)&d_[off + 4], 4);
        Range r{off + 8, off + size};
        if (tag == "TAG0" || tag == "TYPE" || tag == "INDX") walk(r.begin, r.end);
        else if (tag == "SDKV") sdk_.assign((const char*)&d_[r.begin], r.end - r.begin);
        else if (tag == "DATA") data_ = r;
        else if (tag == "TSTR" || tag == "TST1") tst_ = r;
        else if (tag == "TNAM" || tag == "TNA1") tna_ = r;
        else if (tag == "FSTR" || tag == "FST1") fst_ = r;
        else if (tag == "TBOD" || tag == "TBDY") tbd_ = r;
        else if (tag == "ITEM") item_ = r;
        off += size;
    }
}

// Havok compressed integer: the leading bits of the first byte give the length.
uint64_t Tagfile::varint(size_t& p) const {
    if (p >= d_.size()) throw std::runtime_error("tagfile: varint out of bounds");
    uint8_t b = d_[p];
    int n;
    uint64_t v;
    if ((b & 0x80) == 0) { n = 1; v = b; }
    else if ((b & 0xC0) == 0x80) { n = 2; v = b & 0x3f; }
    else if ((b & 0xE0) == 0xC0) { n = 3; v = b & 0x1f; }
    else if ((b & 0xF8) == 0xE0) { n = 4; v = b & 0x07; }
    else if ((b & 0xF8) == 0xE8) { n = 5; v = 0; }
    else if ((b & 0xF8) == 0xF0) { n = 8; v = b & 0x07; }
    else if (b == 0xF8) { n = 9; v = 0; }
    else throw std::runtime_error("tagfile: bad varint prefix");
    if (p + n > d_.size()) throw std::runtime_error("tagfile: varint out of bounds");
    for (int k = 1; k < n; ++k) v = v << 8 | d_[p + k];
    p += n;
    return v;
}

std::vector<std::string> Tagfile::strings(const Range& r) const {
    std::vector<std::string> v;
    size_t s = r.begin;
    for (size_t i = r.begin; i < r.end; ++i)
        if (d_[i] == 0) { v.emplace_back((const char*)&d_[s], i - s); s = i + 1; }
    return v;
}

const Item& Tagfile::item(uint32_t i) const {
    if (i >= items_.size()) throw std::runtime_error("tagfile: bad item index");
    return items_[i];
}

Value Tagfile::itemValue(uint32_t i, uint32_t element) const {
    if (i == 0) return Value();
    const Item& it = item(i);
    if (!it.type) return Value();
    if (element >= it.count) throw std::runtime_error("tagfile: element out of range");
    size_t off = data_.begin + it.offset + (size_t)element * it.type->byteSize();
    if (off > data_.end) throw std::runtime_error("tagfile: item outside DATA");
    return Value(this, it.type, &d_[off]);
}

Value Tagfile::root() const {
    for (uint32_t i = 1; i < items_.size(); ++i)
        if (items_[i].type) return itemValue(i);
    return Value();
}

// ---------------------------------------------------------------- Value

bool Value::has(const std::string& field) const { return t_ && t_->findMember(field) != nullptr; }

Value Value::operator[](const std::string& field) const {
    if (!t_) throw std::runtime_error("access to field '" + field + "' of null value");
    const Member* m = t_->findMember(field);
    if (!m) throw std::runtime_error("type " + t_->name + " has no field '" + field + "'");
    return Value(f_, m->type, p_ + m->offset);
}

int64_t Value::asInt() const {
    uint32_t fmt = t_->fmt();
    uint32_t sz = t_->byteSize();
    bool sign = (fmt & 0x200) != 0;
    switch (sz) {
    case 1: return sign ? (int64_t)(int8_t)p_[0] : (int64_t)p_[0];
    case 2: { uint16_t v; memcpy(&v, p_, 2); return sign ? (int64_t)(int16_t)v : (int64_t)v; }
    case 4: { uint32_t v; memcpy(&v, p_, 4); return sign ? (int64_t)(int32_t)v : (int64_t)v; }
    case 8: { int64_t v; memcpy(&v, p_, 8); return v; }
    }
    throw std::runtime_error("bad int size in " + t_->name);
}

float Value::asFloat() const {
    if ((t_->fmt() & 0xf) != kFloat) return (float)asInt();
    uint32_t sz = t_->byteSize();
    if (sz == 4) { float f; memcpy(&f, p_, 4); return f; }
    if (sz == 8) { double d; memcpy(&d, p_, 8); return (float)d; }
    if (sz == 2) {  // hkHalf16: upper 16 bits of a float
        uint32_t u = uint32_t(p_[0] | p_[1] << 8) << 16;
        float f; memcpy(&f, &u, 4); return f;
    }
    return p_[0];
}

std::string Value::asString() const {
    uint32_t idx; memcpy(&idx, p_, 4);
    if (idx == 0) return std::string();
    const Item& it = f_->item(idx);
    Value v = f_->itemValue(idx);
    const char* s = (const char*)v.p_;
    size_t n = 0;
    while (n < it.count && s[n]) ++n;
    return std::string(s, n);
}

void Value::asFloats(float* out, int n) const {
    // hkVector4/hkQuaternion are T[4] of float; hkFloat3 is a record x,y,z.
    if (has("x")) {
        const char* names[] = {"x", "y", "z", "w"};
        for (int i = 0; i < n; ++i) out[i] = (*this)[names[i]].asFloat();
        return;
    }
    const Type* t = t_;
    while (t && (t->fmt() & 0xf) == kRecord && t->members.size() == 1) t = t->members[0].type;
    const Type* st = t ? t->sub() : nullptr;
    uint32_t es = st ? st->byteSize() : 4;
    for (int i = 0; i < n; ++i) memcpy(&out[i], p_ + i * es, 4);
}

uint32_t Value::itemIndex() const { uint32_t v; memcpy(&v, p_, 4); return v; }

Value Value::deref() const { return f_->itemValue(itemIndex()); }

size_t Value::arraySize() const {
    uint32_t i = itemIndex();
    return i ? f_->item(i).count : 0;
}

Value Value::at(size_t i) const { return f_->itemValue(itemIndex(), (uint32_t)i); }

size_t Value::fixedSize() const { return t_->fmt() >> 8; }

Value Value::fixedAt(size_t i) const {
    const Type* st = t_->sub();
    return Value(f_, st, p_ + i * st->byteSize());
}

}  // namespace hk
