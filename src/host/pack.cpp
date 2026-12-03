// Game data read from one archive file instead of many loose files (pack.h).
//
// data.d3pack, little-endian (tools/make_pack_archive.py writes it):
//   0   "D3PACK1\0"
//   8   u64 index offset
//   16  u64 index size in bytes
//   24  u32 number of files
//   28  u32 0
//   32  the files' bytes, each starting on a 16-byte boundary
//   then the index, one record a file: u64 offset, u64 size, u16 path length, the path
//   (UTF-8, '/' between folders, relative to the archive's folder).
#include "host/pack.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <chrono>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#ifndef O_BINARY
#define O_BINARY 0
#endif

namespace {

const char kMagic[8] = {'D', '3', 'P', 'A', 'C', 'K', '1', '\0'};
const char kName[] = "data.d3pack";

struct Entry {
    long long offset, size;
};

struct Pack {
    std::string root;   // normalised folder, see Key
    int fd;
    std::unordered_map<std::string, Entry> files;  // by Key of the relative path
};

std::mutex g_mutex;
std::vector<Pack *> g_packs;
std::vector<std::string> g_tried;  // folders already looked at, with or without an archive

// Paths compare with either slash, repeated slashes as one, and in any case: Windows and
// macOS file names ignore case, and the game does not always spell a name as the disk does.
std::string Key(const char * path)
{
    std::string out;
    for (const char * p = path; *p; p++)
    {
        char c = *p == '\\' ? '/' : *p;
        if (c == '/' && !out.empty() && out.back() == '/')
        {
            continue;
        }
        out += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    }
    while (out.size() > 1 && out.back() == '/')
    {
        out.pop_back();
    }
    return out;
}

uint64_t U64(const unsigned char * p)
{
    uint64_t v = 0;
    for (int i = 7; i >= 0; i--)
    {
        v = (v << 8) | p[i];
    }
    return v;
}

bool ReadAt(int fd, void * buffer, size_t size, long long at)
{
    size_t done = 0;
    while (done < size)
    {
        long long n = pread(fd, static_cast<char *>(buffer) + done, size - done, at + static_cast<long long>(done));
        if (n <= 0)
        {
            return false;
        }
        done += static_cast<size_t>(n);
    }
    return true;
}

Pack * Load(const std::string & folder)
{
    const std::string path = folder + "/" + kName;
    int fd = open(path.c_str(), O_RDONLY | O_BINARY);
    if (fd < 0)
    {
        return nullptr;
    }
    const auto began = std::chrono::steady_clock::now();
    unsigned char header[32];
    if (!ReadAt(fd, header, sizeof header, 0) || memcmp(header, kMagic, sizeof kMagic) != 0)
    {
        fprintf(stderr, "pack: %s is not an archive this build reads; using the folder's files\n", path.c_str());
        close(fd);
        return nullptr;
    }
    const long long indexOffset = static_cast<long long>(U64(header + 8));
    const long long indexSize = static_cast<long long>(U64(header + 16));
    const uint32_t count = header[24] | header[25] << 8 | header[26] << 16 | static_cast<uint32_t>(header[27]) << 24;
    std::vector<unsigned char> index(static_cast<size_t>(indexSize));
    if (indexOffset < 32 || indexSize < 0 || !ReadAt(fd, index.data(), index.size(), indexOffset))
    {
        fprintf(stderr, "pack: %s has no readable index; using the folder's files\n", path.c_str());
        close(fd);
        return nullptr;
    }
    Pack * pack = new Pack;
    pack->root = Key(folder.c_str());
    pack->fd = fd;
    pack->files.reserve(count);
    size_t at = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        if (at + 18 > index.size())
        {
            break;
        }
        Entry e{static_cast<long long>(U64(&index[at])), static_cast<long long>(U64(&index[at + 8]))};
        const size_t length = index[at + 16] | index[at + 17] << 8;
        at += 18;
        if (at + length > index.size() || e.offset < 32 || e.size < 0 || e.offset + e.size > indexOffset)
        {
            break;
        }
        pack->files[Key(std::string(reinterpret_cast<const char *>(&index[at]), length).c_str())] = e;
        at += length;
    }
    if (pack->files.size() != count)
    {
        fprintf(stderr, "pack: %s's index is damaged after %zu of %u files; using the folder's files\n", path.c_str(),
                pack->files.size(), count);
        close(fd);
        delete pack;
        return nullptr;
    }
    fprintf(stderr, "pack: %u files from %s (index read in %.2f s)\n", count, path.c_str(),
            std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count());
    return pack;
}

}  // namespace

extern "C" long long d3_pack_add_folder(const char * folder)
{
    static const bool off = [] {
        const char * env = getenv("D3_PACK");
        return env && strcmp(env, "0") == 0;
    }();
    if (off || !folder || !*folder)
    {
        return 0;
    }
    std::string key = Key(folder);
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Pack * p : g_packs)
    {
        if (p->root == key)
        {
            return static_cast<long long>(p->files.size());
        }
    }
    for (const std::string & tried : g_tried)
    {
        if (tried == key)
        {
            return 0;
        }
    }
    g_tried.push_back(key);
    std::string trimmed = folder;
    while (trimmed.size() > 1 && (trimmed.back() == '/' || trimmed.back() == '\\'))
    {
        trimmed.pop_back();
    }
    Pack * pack = Load(trimmed);
    if (!pack)
    {
        return 0;
    }
    g_packs.push_back(pack);
    return static_cast<long long>(pack->files.size());
}

extern "C" int d3_pack_find(const char * path, int * fd, long long * offset, long long * size)
{
    if (!path)
    {
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_packs.empty())
    {
        return 0;
    }
    const std::string key = Key(path);
    for (const Pack * p : g_packs)
    {
        if (key.size() > p->root.size() + 1 && key.compare(0, p->root.size(), p->root) == 0 && key[p->root.size()] == '/')
        {
            auto it = p->files.find(key.substr(p->root.size() + 1));
            if (it != p->files.end())
            {
                *fd = p->fd;
                *offset = it->second.offset;
                *size = it->second.size;
                return 1;
            }
        }
    }
    return 0;
}

extern "C" long long d3_pack_read(int fd, long long fileOffset, long long fileSize, long long at, void * buffer,
                                  unsigned long long count)
{
    if (at < 0 || at >= fileSize)
    {
        return 0;
    }
    if (count > static_cast<unsigned long long>(fileSize - at))
    {
        count = static_cast<unsigned long long>(fileSize - at);
    }
    return pread(fd, buffer, static_cast<size_t>(count), fileOffset + at);
}
