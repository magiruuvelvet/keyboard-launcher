#pragma once

#include "core/types.h"

#ifdef KBD_LAUNCHER_ZLIB_NG
#include <zlib-ng.h>
#else
#include <zlib.h>
#endif

using plugin_gz = gzFile;

#ifdef KBD_LAUNCHER_ZLIB_NG

inline plugin_gz plugin_gz_dopen(int fd, const char *mode) {
    return zng_gzdopen(fd, mode);
}

inline plugin_gz plugin_gz_open(const char *path, const char *mode) {
    return zng_gzopen(path, mode);
}

inline bool plugin_gz_buffer(plugin_gz file, u32 size) {
    return zng_gzbuffer(file, size) == 0;
}

inline s32 plugin_gz_read(plugin_gz file, void *buffer, u32 len) {
    return zng_gzread(file, buffer, len);
}

inline s32 plugin_gz_write(plugin_gz file, const void *buffer, u32 len) {
    return zng_gzwrite(file, buffer, len);
}

inline const char *plugin_gz_error(plugin_gz file) {
    s32 code = 0;
    return zng_gzerror(file, &code);
}

inline s32 plugin_gz_close(plugin_gz file) {
    return zng_gzclose(file);
}

inline u32 plugin_crc32(u32 crc, const u8 *data, u32 len) {
    return zng_crc32(crc, data, len);
}

#else

inline plugin_gz plugin_gz_dopen(int fd, const char *mode) {
    return gzdopen(fd, mode);
}

inline plugin_gz plugin_gz_open(const char *path, const char *mode) {
    return gzopen(path, mode);
}

inline bool plugin_gz_buffer(plugin_gz file, u32 size) {
    return gzbuffer(file, size) == 0;
}

inline s32 plugin_gz_read(plugin_gz file, void *buffer, u32 len) {
    return gzread(file, buffer, len);
}

inline s32 plugin_gz_write(plugin_gz file, const void *buffer, u32 len) {
    return gzwrite(file, buffer, len);
}

inline const char *plugin_gz_error(plugin_gz file) {
    int code = 0;
    return gzerror(file, &code);
}

inline s32 plugin_gz_close(plugin_gz file) {
    return gzclose(file);
}

inline u32 plugin_crc32(u32 crc, const u8 *data, u32 len) {
    return static_cast<u32>(crc32(crc, data, len));
}

#endif
