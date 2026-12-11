// One-time upgrade of desktop v1 saves to the console's own save format.
//
// PS4-only builds made from a copy whose eboot.bin has the 2.7.7 update use the game's own
// protobuf schemas (NSDiablo3Decomp tools/desktop_console_formats.py). Saves written before by
// a desktop v1 build hold the same data with renumbered fields (from 100) and the desktop
// saved-attribute keys. This rewrites each account.dat, profile.dat and heroes/*.dat of the
// save folder, field by field, from tables generated from the player's own files
// (save_upgrade.inc, private and never committed). It runs before the game starts, so it reads
// and writes the wire format itself and uses none of the game's code or allocator.
//
// The old files are copied first to <save>/desktop-v1-backup/. A file is replaced only after
// its new contents are written in full, and the save folder's marker changes last, so a run
// cut short is simply run again (files already upgraded are recognised and left alone).
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;

namespace {

struct Message { const char * name; };
struct Field {
    int msg, from, fromType, to, toType, extra, special;
};
struct Required { int msg, number, type, sub; };   // sub: message, or a scalar's default
struct Pair { int map, from, to; };
struct Attrib { int from, to; };
struct Root { const char * file; int msg; };

#define D3_UPGRADE_KEY(k)
#define D3_UPGRADE_ROOT(file, msg)
#define D3_UPGRADE_MESSAGE(index, name) {name},
#define D3_UPGRADE_FIELD(...)
#define D3_UPGRADE_REQUIRED(...)
#define D3_UPGRADE_ENUM(...)
#define D3_UPGRADE_FLAG(...)
#define D3_UPGRADE_ATTRIB(...)
const Message kMessages[] = {
#include D3_SAVE_UPGRADE_INC
};
#undef D3_UPGRADE_MESSAGE
#define D3_UPGRADE_MESSAGE(index, name)
#undef D3_UPGRADE_FIELD
#define D3_UPGRADE_FIELD(msg, from, fromType, to, toType, extra, special) {msg, from, fromType, to, toType, extra, special},
const Field kFields[] = {
#include D3_SAVE_UPGRADE_INC
};
#undef D3_UPGRADE_FIELD
#define D3_UPGRADE_FIELD(...)
#undef D3_UPGRADE_REQUIRED
#define D3_UPGRADE_REQUIRED(msg, number, type, sub) {msg, number, type, sub},
const Required kRequired[] = {
#include D3_SAVE_UPGRADE_INC
    {-1, 0, 0, 0}
};
#undef D3_UPGRADE_REQUIRED
#define D3_UPGRADE_REQUIRED(...)
#undef D3_UPGRADE_ENUM
#define D3_UPGRADE_ENUM(map, from, to) {map, from, to},
const Pair kEnums[] = {
#include D3_SAVE_UPGRADE_INC
    {-1, 0, 0}
};
#undef D3_UPGRADE_ENUM
#define D3_UPGRADE_ENUM(...)
#undef D3_UPGRADE_FLAG
#define D3_UPGRADE_FLAG(map, from, to) {map, from, to},
const Pair kFlags[] = {
#include D3_SAVE_UPGRADE_INC
    {-1, 0, 0}
};
#undef D3_UPGRADE_FLAG
#define D3_UPGRADE_FLAG(...)
#undef D3_UPGRADE_ATTRIB
#define D3_UPGRADE_ATTRIB(from, to) {from, to},
const Attrib kAttribs[] = {
#include D3_SAVE_UPGRADE_INC
    {-1, 0}
};
#undef D3_UPGRADE_ATTRIB
#define D3_UPGRADE_ATTRIB(...)
#undef D3_UPGRADE_ROOT
#define D3_UPGRADE_ROOT(file, msg) {file, msg},
const Root kRoots[] = {
#include D3_SAVE_UPGRADE_INC
};
#undef D3_UPGRADE_ROOT
#define D3_UPGRADE_ROOT(file, msg)
#undef D3_UPGRADE_KEY
#define D3_UPGRADE_KEY(k) k
const uint64_t kKey =
#include D3_SAVE_UPGRADE_INC
;
#undef D3_UPGRADE_KEY

const int kMessageCount = int(sizeof(kMessages) / sizeof(kMessages[0]));

// FieldDescriptorProto.Type.
enum {
    T_DOUBLE = 1, T_FLOAT, T_INT64, T_UINT64, T_INT32, T_FIXED64, T_FIXED32, T_BOOL, T_STRING,
    T_GROUP, T_MESSAGE, T_BYTES, T_UINT32, T_ENUM, T_SFIXED32, T_SFIXED64, T_SINT32, T_SINT64
};

int WireType(int type)
{
    switch (type)
    {
    case T_DOUBLE: case T_FIXED64: case T_SFIXED64: return 1;
    case T_FLOAT: case T_FIXED32: case T_SFIXED32: return 5;
    case T_STRING: case T_MESSAGE: case T_BYTES: return 2;
    default: return 0;
    }
}

struct Value {
    bool real = false;
    int64_t i = 0;
    double d = 0;
};

bool ReadVarint(const uint8_t *& p, const uint8_t * end, uint64_t & out)
{
    out = 0;
    for (int shift = 0; shift < 70 && p < end; shift += 7)
    {
        const uint8_t byte = *p++;
        out |= uint64_t(byte & 127) << shift;
        if (byte < 128)
            return true;
    }
    return false;
}

void WriteVarint(std::string & out, uint64_t v)
{
    while (v >= 128)
    {
        out += char(uint8_t(v) | 128);
        v >>= 7;
    }
    out += char(uint8_t(v));
}

void WriteFixed(std::string & out, uint64_t v, int bytes)
{
    for (int i = 0; i < bytes; i++)
        out += char(uint8_t(v >> (8 * i)));
}

uint64_t ReadFixed(const uint8_t * p, int bytes)
{
    uint64_t v = 0;
    for (int i = 0; i < bytes; i++)
        v |= uint64_t(p[i]) << (8 * i);
    return v;
}

Value Decode(int type, uint64_t raw)
{
    Value v;
    switch (type)
    {
    case T_SINT32: case T_SINT64:
        v.i = int64_t(raw >> 1) ^ -int64_t(raw & 1);
        break;
    case T_FIXED32: v.i = int64_t(uint32_t(raw)); break;
    case T_SFIXED32: v.i = int32_t(uint32_t(raw)); break;
    case T_INT32: v.i = int32_t(uint32_t(raw)); break;
    case T_UINT32: v.i = int64_t(uint32_t(raw)); break;
    case T_DOUBLE: { double d; uint64_t r = raw; std::memcpy(&d, &r, 8); v.real = true; v.d = d; break; }
    case T_FLOAT: { float f; uint32_t r = uint32_t(raw); std::memcpy(&f, &r, 4); v.real = true; v.d = f; break; }
    default: v.i = int64_t(raw); break;
    }
    return v;
}

void Encode(std::string & out, int number, int type, Value v)
{
    if (v.real && type != T_DOUBLE && type != T_FLOAT)
        v.i = int64_t(v.d);
    else if (!v.real && (type == T_DOUBLE || type == T_FLOAT))
        v.d = double(v.i);
    WriteVarint(out, (uint64_t(number) << 3) | uint64_t(WireType(type)));
    switch (type)
    {
    case T_INT32: WriteVarint(out, uint64_t(int64_t(int32_t(v.i)))); break;
    case T_UINT32: WriteVarint(out, uint32_t(v.i)); break;
    case T_BOOL: WriteVarint(out, v.i != 0); break;
    case T_SINT32: { const int32_t n = int32_t(v.i); WriteVarint(out, uint32_t((uint32_t(n) << 1) ^ uint32_t(n >> 31))); break; }
    case T_SINT64: WriteVarint(out, (uint64_t(v.i) << 1) ^ uint64_t(v.i >> 63)); break;
    case T_FIXED32: case T_SFIXED32: WriteFixed(out, uint32_t(v.i), 4); break;
    case T_FIXED64: case T_SFIXED64: WriteFixed(out, uint64_t(v.i), 8); break;
    case T_DOUBLE: { uint64_t r; std::memcpy(&r, &v.d, 8); WriteFixed(out, r, 8); break; }
    case T_FLOAT: { const float f = float(v.d); uint32_t r; std::memcpy(&r, &f, 4); WriteFixed(out, r, 4); break; }
    default: WriteVarint(out, uint64_t(v.i)); break;   // int64, uint64, enum
    }
}

void WriteBytes(std::string & out, int number, const std::string & data)
{
    WriteVarint(out, (uint64_t(number) << 3) | 2);
    WriteVarint(out, data.size());
    out += data;
}

bool IsScalar(int type)
{
    return type != T_STRING && type != T_BYTES && type != T_MESSAGE && type != T_GROUP;
}

// A converted value, or false when the value has no console meaning (the field is dropped).
bool Special(const Field & f, Value & v)
{
    if (f.special == 1)
    {
        // A saved attribute key: 12-bit saved id, 20-bit parameter (FastAttribKey).
        const int32_t key = int32_t(v.i);
        const int id = key & 0xfff;
        for (const Attrib * a = kAttribs; a->from >= 0; a++)
            if (a->from == id)
            {
                v.i = int32_t(uint32_t(a->to) | (uint32_t(key) & ~0xfffu));
                return true;
            }
        return false;
    }
    if (f.special == 2)
    {
        // A bit field of an enum's values (Account.Digest.flags).
        uint64_t bits = 0;
        for (const Pair * p = kFlags; p->map >= 0; p++)
            if (p->map == f.extra && (uint64_t(v.i) >> p->from) & 1)
                bits |= uint64_t(1) << p->to;
        v.i = int64_t(bits);
        return true;
    }
    if (f.special == 3)
    {
        for (const Pair * p = kEnums; p->map >= 0; p++)
            if (p->map == f.extra && p->from == v.i)
            {
                v.i = p->to;
                return true;
            }
        return false;
    }
    return true;
}

// Rewrites one message. Returns false on malformed input. *keep is false when the message
// should be left out of its parent (a saved attribute the console does not save).
bool Transcode(int msg, const uint8_t * p, const uint8_t * end, std::string & out, bool * keep)
{
    std::set<int> written;
    *keep = true;
    while (p < end)
    {
        uint64_t tag;
        if (!ReadVarint(p, end, tag))
            return false;
        const int number = int(tag >> 3), wire = int(tag & 7);
        const uint8_t * data = p;
        size_t size = 0;
        uint64_t raw = 0;
        switch (wire)
        {
        case 0:
            if (!ReadVarint(p, end, raw))
                return false;
            break;
        case 1: case 5:
            size = wire == 1 ? 8 : 4;
            if (size_t(end - p) < size)
                return false;
            raw = ReadFixed(p, int(size));
            p += size;
            break;
        case 2:
        {
            uint64_t length;
            if (!ReadVarint(p, end, length) || length > uint64_t(end - p))
                return false;
            data = p;
            size = size_t(length);
            p += size;
            break;
        }
        default:
            return false;   // groups are not used by any save message
        }
        const Field * f = nullptr;
        for (const Field & candidate : kFields)
            if (candidate.msg == msg && candidate.from == number)
            {
                f = &candidate;
                break;
            }
        if (!f)
            continue;   // not in the desktop schema (or dropped): nothing to carry over
        if (f->fromType == T_MESSAGE)
        {
            if (wire != 2)
                continue;
            std::string inner;
            bool keepInner;
            if (!Transcode(f->extra, data, data + size, inner, &keepInner))
                return false;
            if (keepInner)
            {
                WriteBytes(out, f->to, inner);
                written.insert(f->to);
            }
            continue;
        }
        if (!IsScalar(f->fromType))
        {
            if (wire == 2)
            {
                WriteBytes(out, f->to, std::string(reinterpret_cast<const char *>(data), size));
                written.insert(f->to);
            }
            continue;
        }
        // A scalar: one value, or a packed run of them.
        std::vector<uint64_t> raws;
        if (wire == 2)
        {
            const uint8_t * q = data, * qend = data + size;
            const int fromWire = WireType(f->fromType);
            while (q < qend)
            {
                uint64_t r;
                if (fromWire == 0)
                {
                    if (!ReadVarint(q, qend, r))
                        return false;
                }
                else
                {
                    const int n = fromWire == 1 ? 8 : 4;
                    if (qend - q < n)
                        return false;
                    r = ReadFixed(q, n);
                    q += n;
                }
                raws.push_back(r);
            }
        }
        else if (wire == WireType(f->fromType))
        {
            raws.push_back(raw);
        }
        for (uint64_t r : raws)
        {
            Value v = Decode(f->fromType, r);
            if (!Special(*f, v))
            {
                if (f->special == 1)
                    *keep = false;
                continue;
            }
            // Repeated console fields are written unpacked: protobuf parsers take both forms.
            Encode(out, f->to, f->toType, v);
            written.insert(f->to);
        }
    }
    // Every field the console requires, so that the game's parser accepts the message.
    for (const Required * r = kRequired; r->msg >= 0; r++)
    {
        if (r->msg != msg || written.count(r->number))
            continue;
        if (r->type == T_MESSAGE)
        {
            std::string inner;
            bool keepInner;
            Transcode(r->sub, nullptr, nullptr, inner, &keepInner);
            WriteBytes(out, r->number, inner);
        }
        else if (r->type == T_STRING || r->type == T_BYTES)
            WriteBytes(out, r->number, std::string());
        else
        {
            Value v;
            v.i = r->sub;   // the console's declared default
            Encode(out, r->number, r->type, v);
        }
    }
    return true;
}

void Xor64(std::string & data, bool encode)
{
    uint64_t key = kKey;
    for (char & c : data)
    {
        const uint8_t in = uint8_t(c);
        const uint8_t out = in ^ uint8_t(key);
        const uint8_t plain = encode ? in : out;
        c = char(out);
        key = (key >> 8) | ((key ^ plain) << 56);
    }
}

bool ReadFile(const fs::path & path, std::string & data)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    data.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !file.bad();
}

bool WriteFile(const fs::path & path, const std::string & data)
{
    const fs::path temp = path.string() + ".upgrade.tmp";
    {
        std::ofstream file(temp, std::ios::binary | std::ios::trunc);
        file.write(data.data(), std::streamsize(data.size()));
        file.close();
        if (!file)
            return false;
    }
    std::error_code ec;
    fs::rename(temp, path, ec);
    return !ec;
}

// Whether a plain (decoded) save holds the desktop v1 format: its first field number is 100
// or more (every desktop v1 field is; no console save field is).
bool IsDesktop(const std::string & plain)
{
    const uint8_t * p = reinterpret_cast<const uint8_t *>(plain.data());
    uint64_t tag;
    return !plain.empty() && ReadVarint(p, p + plain.size(), tag) && (tag >> 3) >= 100;
}

bool UpgradeFile(const fs::path & path, int msg, std::string & error)
{
    std::string data;
    if (!ReadFile(path, data))
    {
        error = "cannot read " + path.string();
        return false;
    }
    Xor64(data, false);
    if (!IsDesktop(data))
        return true;    // empty, or upgraded already
    std::string out;
    bool keep;
    const uint8_t * p = reinterpret_cast<const uint8_t *>(data.data());
    if (!Transcode(msg, p, p + data.size(), out, &keep))
    {
        error = "cannot read the saved data in " + path.string();
        return false;
    }
    Xor64(out, true);
    if (!WriteFile(path, out))
    {
        error = "cannot write " + path.string();
        return false;
    }
    return true;
}

// The save files of one user folder (<save>/<32 hex digits>), with the message each holds.
std::vector<std::pair<fs::path, int>> SaveFiles(const fs::path & user)
{
    std::vector<std::pair<fs::path, int>> files;
    std::error_code ec;
    for (const Root & root : kRoots)
    {
        const std::string pattern = root.file;
        const size_t star = pattern.find("/*");
        if (star == std::string::npos)
        {
            if (fs::is_regular_file(user / pattern, ec))
                files.emplace_back(user / pattern, root.msg);
            continue;
        }
        const fs::path folder = user / pattern.substr(0, star);
        const std::string suffix = pattern.substr(star + 2);
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
        {
            const std::string name = it->path().filename().string();
            if (it->is_regular_file(ec) && name.size() > suffix.size() &&
                name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0)
                files.emplace_back(it->path(), root.msg);
        }
    }
    return files;
}

bool IsUserFolder(const fs::path & path)
{
    const std::string name = path.filename().string();
    if (name.size() != 32)
        return false;
    for (char c : name)
        if (!std::isxdigit(uint8_t(c)))
            return false;
    return true;
}

}  // namespace

// Upgrades every desktop v1 save under the save folder. Returns the number of files looked at,
// or -1 with a message.
int d3_upgrade_desktop_saves(const fs::path & save, std::string & error)
{
    (void)kMessageCount;
    std::error_code ec;
    std::vector<std::pair<fs::path, int>> files;
    for (fs::directory_iterator it(save, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_directory(ec) && IsUserFolder(it->path()))
            for (auto & file : SaveFiles(it->path()))
                files.push_back(file);
    if (ec)
    {
        error = "cannot list " + save.string();
        return -1;
    }
    // The backup is made once: a run cut short and run again keeps the first, untouched copy.
    const fs::path backup = save / "desktop-v1-backup";
    if (!fs::exists(backup, ec))
    {
        const fs::path partial = save / "desktop-v1-backup.tmp";
        fs::remove_all(partial, ec);
        for (const auto & file : files)
        {
            const fs::path target = partial / fs::relative(file.first, save, ec);
            fs::create_directories(target.parent_path(), ec);
            if (ec || !fs::copy_file(file.first, target, fs::copy_options::overwrite_existing, ec))
            {
                error = "cannot back up " + file.first.string();
                return -1;
            }
        }
        fs::create_directories(partial, ec);
        fs::rename(partial, backup, ec);
        if (ec)
        {
            error = "cannot back up the saves to " + backup.string();
            return -1;
        }
    }
    for (const auto & file : files)
        if (!UpgradeFile(file.first, file.second, error))
            return -1;
    return int(files.size());
}
