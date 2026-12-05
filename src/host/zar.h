// The PS4 copy's archives read straight from a ZArchive (.zar), the one-file form of a dumped
// game that shadPS4 runs (zar.cpp; issue #50).
//
// The setup lists each archive the game reads with the path it has through the .zar
// (D:/PS4/CUSA00242.zar/CPKs/Act1.cpk) in <game>/ps4game-files.txt (tools/ps4/ps4game.py), and
// nn::fs opens such a path here. Nothing is unpacked to disk: the .zar's 64 KiB blocks are
// read and decompressed (zstd) as the game asks for them, a few kept in memory. Built without
// zstd (D3_ZAR off) every open fails and says so.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Whether a path goes through a .zar file (it has ".zar/" or ".zar\" in it, any case).
int d3_zar_path(const char * path);

// Opens a file inside a .zar by such a path: a handle, or null (errno set) when the archive
// or the file in it is missing. *size is the file's size.
void * d3_zar_open(const char * path, long long * size);

// Reads like pread: up to count bytes from `at`; the number read, or -1 on a damaged archive.
long long d3_zar_read(void * file, long long at, void * buffer, unsigned long long count);

void d3_zar_close(void * file);

// The size of a file inside a .zar (as stat would give it): 0 when it is there, else -1.
int d3_zar_size(const char * path, long long * size);

#ifdef __cplusplus
}
#endif
