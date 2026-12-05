// The PS4 copy's archives read straight from a ZArchive (.zar): see zar.h.
//
// The format (github.com/Exzap/ZArchive, MIT-0; tools/ps4/zar.py reads it the same way): the
// files' bytes one after another, cut into 64 KiB blocks each compressed with zstd (a block that
// would not shrink is stored as it is), an offset record for every 16 blocks (where the first
// starts, then each one's size - 1), a table of names, the file tree (each folder's entries side
// by side, the root first) and a 144-byte footer at the end. Numbers are big-endian.
#include "host/zar.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifdef D3_ZAR
#include "zstd.h"
#endif

#ifndef O_BINARY
#define O_BINARY 0
#endif

namespace {

constexpr uint64_t kBlock = 64 * 1024;
constexpr uint64_t kPerRecord = 16;
constexpr uint32_t kMagic = 0x169f52d6;
constexpr uint32_t kVersion1 = 0x61bf3a01;
constexpr size_t kFooter = 16 * 6 + 32 + 8 + 4 + 4;
constexpr size_t kCacheBlocks = 256;   // 16 MiB of a .zar's blocks kept, the latest used

uint64_t Big(const uint8_t * p, int n)
{
    uint64_t v = 0;
    for (int i = 0; i < n; i++)
    {
        v = (v << 8) | p[i];
    }
    return v;
}

bool ReadAll(int fd, uint64_t at, void * out, size_t size)
{
    size_t done = 0;
    while (done < size)
    {
        long long n = pread(fd, static_cast<char *>(out) + done, size - done, static_cast<long long>(at + done));
        if (n <= 0)
        {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

struct Entry {
    uint32_t name, a, b, c;   // a file: offset low, size low, high bits; a folder: first entry, count
    bool File() const { return (name & 0x80000000u) != 0; }
    uint64_t Offset() const { return a | (static_cast<uint64_t>(c & 0xffff) << 32); }
    uint64_t Size() const { return b | (static_cast<uint64_t>(c & 0xffff0000u) << 16); }
};

using Block = std::shared_ptr<std::vector<uint8_t>>;

struct Archive {
    std::string path;
    int fd = -1;
    uint64_t data = 0, dataSize = 0;
    std::vector<uint8_t> records;   // as on disk: 40 bytes each
    std::vector<uint8_t> names;
    std::vector<Entry> tree;
    std::mutex mutex;
    std::list<uint64_t> order;      // most recently used first
    std::unordered_map<uint64_t, std::pair<Block, std::list<uint64_t>::iterator>> cache;

    std::string Name(uint32_t offset) const
    {
        offset &= 0x7fffffff;
        if (offset == 0x7fffffff || offset >= names.size())
        {
            return std::string();
        }
        size_t n = names[offset] & 0x7f;
        if (names[offset] & 0x80)
        {
            if (offset + 1 >= names.size())
            {
                return std::string();
            }
            n |= static_cast<size_t>(names[offset + 1]) << 7;
            offset += 2;
        }
        else
        {
            offset += 1;
        }
        if (offset + n > names.size())
        {
            return std::string();
        }
        return std::string(reinterpret_cast<const char *>(names.data()) + offset, n);
    }

    // The entry a path inside the archive names (any case, either slash), or -1.
    long long Find(const std::string & inner) const
    {
        uint32_t node = 0;
        size_t at = 0;
        while (at < inner.size())
        {
            size_t end = inner.find_first_of("/\\", at);
            if (end == std::string::npos)
            {
                end = inner.size();
            }
            std::string part = inner.substr(at, end - at);
            at = end + 1;
            if (part.empty() || part == ".")
            {
                continue;
            }
            if (tree[node].File())
            {
                return -1;
            }
            bool found = false;
            for (uint64_t i = tree[node].a, last = static_cast<uint64_t>(tree[node].a) + tree[node].b;
                 i < last && i < tree.size(); i++)
            {
                std::string name = Name(tree[i].name);
                if (name.size() == part.size() && strncasecmp(name.c_str(), part.c_str(), name.size()) == 0)
                {
                    node = static_cast<uint32_t>(i);
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                return -1;
            }
        }
        return node;
    }

    Block Load(uint64_t index)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            auto it = cache.find(index);
            if (it != cache.end())
            {
                order.splice(order.begin(), order, it->second.second);
                return it->second.first;
            }
        }
        uint64_t record = index / kPerRecord;
        if ((record + 1) * 40 > records.size())
        {
            return nullptr;
        }
        const uint8_t * r = records.data() + record * 40;
        uint64_t at = Big(r, 8);
        for (uint64_t i = 0; i < index % kPerRecord; i++)
        {
            at += Big(r + 8 + 2 * i, 2) + 1;
        }
        uint64_t size = Big(r + 8 + 2 * (index % kPerRecord), 2) + 1;
        if (at + size > dataSize)
        {
            return nullptr;
        }
        Block block = std::make_shared<std::vector<uint8_t>>(kBlock);
        if (size == kBlock)
        {
            if (!ReadAll(fd, data + at, block->data(), kBlock))
            {
                return nullptr;
            }
        }
        else
        {
#ifdef D3_ZAR
            std::vector<uint8_t> packed(size);
            if (!ReadAll(fd, data + at, packed.data(), size)
                || ZSTD_decompress(block->data(), kBlock, packed.data(), size) != kBlock)
            {
                return nullptr;
            }
#else
            return nullptr;
#endif
        }
        std::lock_guard<std::mutex> lock(mutex);
        if (cache.find(index) == cache.end())
        {
            order.push_front(index);
            cache[index] = {block, order.begin()};
            if (cache.size() > kCacheBlocks)
            {
                cache.erase(order.back());
                order.pop_back();
            }
        }
        return block;
    }
};

Archive * Open(const std::string & path)
{
    int fd = open(path.c_str(), O_RDONLY | O_BINARY);
    if (fd < 0)
    {
        return nullptr;
    }
    struct stat st;
    uint8_t footer[kFooter];
    if (fstat(fd, &st) != 0 || static_cast<uint64_t>(st.st_size) <= kFooter
        || !ReadAll(fd, static_cast<uint64_t>(st.st_size) - kFooter, footer, kFooter))
    {
        close(fd);
        return nullptr;
    }
    uint64_t size = static_cast<uint64_t>(st.st_size);
    uint64_t section[12];
    for (int i = 0; i < 12; i++)
    {
        section[i] = Big(footer + 8 * i, 8);
    }
    const uint8_t * tail = footer + 96 + 32;
    bool fits = Big(tail, 8) == size;
    for (int i = 0; i < 6; i++)
    {
        fits = fits && section[2 * i] + section[2 * i + 1] <= size;
    }
    if (Big(tail + 12, 4) != kMagic || Big(tail + 8, 4) != kVersion1 || !fits || section[3] % 40 || !section[3]
        || section[7] % 16 || !section[7] || section[5] > 0x7fffffff)
    {
        fprintf(stderr, "zar: %s is not a ZArchive, or is damaged\n", path.c_str());
        close(fd);
        return nullptr;
    }
    auto * a = new Archive;
    a->path = path;
    a->fd = fd;
    a->data = section[0];
    a->dataSize = section[1];
    a->records.resize(section[3]);
    a->names.resize(section[5]);
    std::vector<uint8_t> tree(section[7]);
    if (!ReadAll(fd, section[2], a->records.data(), a->records.size())
        || !ReadAll(fd, section[4], a->names.data(), a->names.size()) || !ReadAll(fd, section[6], tree.data(), tree.size()))
    {
        fprintf(stderr, "zar: could not read %s\n", path.c_str());
        close(fd);
        delete a;
        return nullptr;
    }
    for (size_t i = 0; i < tree.size(); i += 16)
    {
        const uint8_t * p = tree.data() + i;
        a->tree.push_back({static_cast<uint32_t>(Big(p, 4)), static_cast<uint32_t>(Big(p + 4, 4)),
                           static_cast<uint32_t>(Big(p + 8, 4)), static_cast<uint32_t>(Big(p + 12, 4))});
    }
    if (a->tree[0].File())
    {
        fprintf(stderr, "zar: %s has no root folder\n", path.c_str());
        close(fd);
        delete a;
        return nullptr;
    }
    fprintf(stderr, "zar: reading the game's archives from %s\n", path.c_str());
    return a;
}

// Where a path goes through a .zar: the index just past ".zar" (at a slash), or 0.
size_t ZarEnd(const char * path)
{
    for (const char * p = path; (p = strchr(p, '.')) != nullptr; p++)
    {
        if (strncasecmp(p, ".zar", 4) == 0 && (p[4] == '/' || p[4] == '\\'))
        {
            return static_cast<size_t>(p + 4 - path);
        }
    }
    return 0;
}

// The archive a path goes through (opened once, kept for the program's life) and the entry it
// names in it; null when there is none.
Archive * Lookup(const char * path, long long * node)
{
    static std::mutex mutex;
    static std::map<std::string, Archive *> archives;
    size_t end = ZarEnd(path);
    if (!end)
    {
        return nullptr;
    }
    std::string outer(path, end);
    Archive * a;
    {
        std::lock_guard<std::mutex> lock(mutex);
        auto it = archives.find(outer);
        if (it == archives.end())
        {
            it = archives.emplace(outer, Open(outer)).first;
        }
        a = it->second;
    }
    if (!a)
    {
        return nullptr;
    }
    *node = a->Find(path + end + 1);
    return *node >= 0 ? a : nullptr;
}

struct ZarFile {
    Archive * archive;
    uint64_t offset, size;
};

}  // namespace

extern "C" int d3_zar_path(const char * path)
{
    return path && ZarEnd(path) != 0;
}

extern "C" void * d3_zar_open(const char * path, long long * size)
{
    long long node = -1;
    Archive * a = Lookup(path, &node);
    if (!a || !a->tree[node].File())
    {
        errno = ENOENT;
        return nullptr;
    }
#ifndef D3_ZAR
    static bool said = false;
    if (!said)
    {
        said = true;
        fprintf(stderr, "zar: this build reads no .zar (built without zstd: D3_ZAR is off)\n");
    }
    (void)size;
    errno = ENOTSUP;
    return nullptr;
#else
    *size = static_cast<long long>(a->tree[node].Size());
    return new ZarFile{a, a->tree[node].Offset(), a->tree[node].Size()};
#endif
}

extern "C" long long d3_zar_read(void * file, long long at, void * buffer, unsigned long long count)
{
    const ZarFile * f = static_cast<const ZarFile *>(file);
    if (at < 0 || static_cast<uint64_t>(at) >= f->size)
    {
        return 0;
    }
    uint64_t left = count < f->size - at ? count : f->size - at;
    uint64_t pos = f->offset + at;
    uint8_t * out = static_cast<uint8_t *>(buffer);
    long long done = 0;
    while (left)
    {
        Block block = f->archive->Load(pos / kBlock);
        if (!block)
        {
            fprintf(stderr, "zar: %s: a damaged block (%llu)\n", f->archive->path.c_str(),
                    static_cast<unsigned long long>(pos / kBlock));
            errno = EIO;
            return done ? done : -1;
        }
        uint64_t in = pos % kBlock;
        uint64_t n = kBlock - in < left ? kBlock - in : left;
        memcpy(out + done, block->data() + in, n);
        done += static_cast<long long>(n);
        pos += n;
        left -= n;
    }
    return done;
}

extern "C" void d3_zar_close(void * file)
{
    delete static_cast<ZarFile *>(file);
}

extern "C" int d3_zar_size(const char * path, long long * size)
{
    long long node = -1;
    Archive * a = Lookup(path, &node);
    if (!a || !a->tree[node].File())
    {
        return -1;
    }
    *size = static_cast<long long>(a->tree[node].Size());
    return 0;
}
