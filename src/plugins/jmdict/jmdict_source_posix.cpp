#include "plugins/jmdict/jmdict_source.h"

#include "core/types.h"
#include "plugins/jmdict/jmdict_gz.h"

#include <cerrno>
#include <cstring>
#include <string>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

namespace {

constexpr u32 GZ_BUFFER = 128 * 1024;
constexpr u32 CHUNK = 256 * 1024;

// expat 2.9.0 deprecates the line number that wraps around at 32 bits for a 64-bit one
u64 line_of(XML_Parser parser) {
#if XML_MAJOR_VERSION > 2 || (XML_MAJOR_VERSION == 2 && XML_MINOR_VERSION >= 9)
    return XML_GetCurrentLineNumber64(parser);
#else
    return static_cast<u64>(XML_GetCurrentLineNumber(parser));
#endif
}

} // namespace

int jmdict_source_open(const std::string &path, plugin_file_id *id, jmdict_failure *failure) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        failure->problem = errno == ENOENT ? jmdict_problem::missing : jmdict_problem::unreadable;
        failure->cause = std::strerror(errno);
        return -1;
    }
    if (!plugin_file_fstat(fd, id, &failure->cause)) {
        failure->problem = jmdict_problem::unreadable;
        ::close(fd);
        return -1;
    }
    return fd;
}

void jmdict_source_close(int fd) {
    ::close(fd);
}

bool jmdict_source_parse(int fd, const std::atomic<bool> &stop, XML_Parser parser, jmdict_failure *failure) {
    // gzclose closes the descriptor it was given, which has to leave fd open
    const int copy = ::fcntl(fd, F_DUPFD_CLOEXEC, 0);

    if (copy < 0) {
        failure->problem = jmdict_problem::unreadable;
        failure->cause = std::strerror(errno);
        return false;
    }

    const jmdict_gz gz = jmdict_gz_dopen(copy, "rb");

    if (gz == nullptr) {
        failure->problem = jmdict_problem::unreadable;
        failure->cause = "decompressor: initialization failed";
        ::close(copy);
        return false;
    }

    const auto gz_guard = scope_guard{[gz] {
        jmdict_gz_close(gz);
    }};

    jmdict_gz_buffer(gz, GZ_BUFFER);

    std::vector<char> chunk(CHUNK);
    u64 total = 0;

    for (;;) {
        if (stop.load(std::memory_order_relaxed)) {
            failure->problem = jmdict_problem::stopped;
            return false;
        }

        // input without the gzip signature passes through unchanged, gzread's transparent mode
        const s32 n = jmdict_gz_read(gz, chunk.data(), CHUNK);
        if (n < 0) {
            failure->problem = jmdict_problem::unreadable;
            failure->cause = jmdict_gz_error(gz);
            return false;
        }

        total += static_cast<u64>(n);
        if (total > JMDICT_MAX_DOCUMENT) {
            failure->problem = jmdict_problem::too_large;
            failure->cause = "decompressed size too large (max 1 GiB)";
            return false;
        }

        const bool last = n == 0;
        if (XML_Parse(parser, chunk.data(), n, last ? XML_TRUE : XML_FALSE) != XML_STATUS_OK) {
            failure->problem = jmdict_problem::malformed;
            failure->cause =
                "line " + std::to_string(line_of(parser)) + ": " + XML_ErrorString(XML_GetErrorCode(parser));
            return false;
        }

        if (last) {
            return true;
        }
    }
}
