#pragma once

#include "core/types.h"

// zlib-ng's native API prefixes every name with zng_ and takes fixed-width lengths. these wrappers
// give both libraries one interface

#ifdef KBD_LAUNCHER_ZLIB_NG
#include <zlib-ng.h>
#else
#include <zlib.h>
#endif

using jmdict_gz = gzFile;

#ifdef KBD_LAUNCHER_ZLIB_NG

inline jmdict_gz jmdict_gz_dopen(int fd, const char *mode) {
    return zng_gzdopen(fd, mode);
}

inline jmdict_gz jmdict_gz_open(const char *path, const char *mode) {
    return zng_gzopen(path, mode);
}

inline bool jmdict_gz_buffer(jmdict_gz file, u32 size) {
    return zng_gzbuffer(file, size) == 0;
}

inline s32 jmdict_gz_read(jmdict_gz file, void *buffer, u32 len) {
    return zng_gzread(file, buffer, len);
}

inline s32 jmdict_gz_write(jmdict_gz file, const void *buffer, u32 len) {
    return zng_gzwrite(file, buffer, len);
}

inline const char *jmdict_gz_error(jmdict_gz file) {
    s32 code = 0;
    return zng_gzerror(file, &code);
}

inline s32 jmdict_gz_close(jmdict_gz file) {
    return zng_gzclose(file);
}

inline u32 jmdict_crc32(u32 crc, const u8 *data, u32 len) {
    return zng_crc32(crc, data, len);
}

#else

inline jmdict_gz jmdict_gz_dopen(int fd, const char *mode) {
    return gzdopen(fd, mode);
}

inline jmdict_gz jmdict_gz_open(const char *path, const char *mode) {
    return gzopen(path, mode);
}

inline bool jmdict_gz_buffer(jmdict_gz file, u32 size) {
    return gzbuffer(file, size) == 0;
}

// len stays below INT_MAX for every caller, which zlib's int result needs
inline s32 jmdict_gz_read(jmdict_gz file, void *buffer, u32 len) {
    return gzread(file, buffer, len);
}

inline s32 jmdict_gz_write(jmdict_gz file, const void *buffer, u32 len) {
    return gzwrite(file, buffer, len);
}

inline const char *jmdict_gz_error(jmdict_gz file) {
    int code = 0;
    return gzerror(file, &code);
}

inline s32 jmdict_gz_close(jmdict_gz file) {
    return gzclose(file);
}

inline u32 jmdict_crc32(u32 crc, const u8 *data, u32 len) {
    return static_cast<u32>(crc32(crc, data, len));
}

#endif
