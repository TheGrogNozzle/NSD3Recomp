// Game data read from one archive file instead of many loose files (pack.cpp).
//
// A data folder may hold data.d3pack, made by tools/make_pack_archive.py from the folder's
// own files. When it does, a file under the folder is read from the archive if the archive
// has it; anything it lacks (a mod's new file, index.txt) is still read from the folder.
// Opening one archive instead of tens of thousands of files keeps the first start fast
// where each new file is slow to open (Windows, with real-time virus scanning: #8).
// D3_PACK=0 ignores every archive.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Looks for <folder>/data.d3pack and loads its index, once per folder. Returns the number
// of files it holds, 0 when there is no (usable) archive.
long long d3_pack_add_folder(const char * folder);

// A file in an archive, by its full host path (any case, either slash): true, with the
// archive's file descriptor and where the file's bytes lie in it. The descriptor stays
// open for the program's life and is shared, so read it only with pread.
int d3_pack_find(const char * path, int * fd, long long * offset, long long * size);

// Reads a found file's bytes: like pread, within [offset, offset + size) of the archive.
long long d3_pack_read(int fd, long long fileOffset, long long fileSize, long long at, void * buffer,
                       unsigned long long count);

#ifdef __cplusplus
}
#endif
