#include "plugins/shared/plugin_file.h"

#include "core/types.h"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

std::string errno_text() {
    return std::strerror(errno);
}

plugin_file_id id_of(const struct stat &st) {
    plugin_file_id id;
    id.device = static_cast<u64>(st.st_dev);
    id.inode = static_cast<u64>(st.st_ino);
    id.size = static_cast<u64>(st.st_size);
    id.mtime_sec = static_cast<s64>(st.st_mtim.tv_sec);
    id.mtime_nsec = static_cast<s64>(st.st_mtim.tv_nsec);
    return id;
}

bool write_all(int fd, std::span<const u8> bytes) {
    std::size_t done = 0;

    while (done < bytes.size()) {
        const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (n < 0 && errno == EINTR) {
            continue;
        }
        if (n <= 0) {
            return false;
        }

        done += static_cast<std::size_t>(n);
    }

    return true;
}

} // namespace

plugin_file_status plugin_file_stat(const std::string &path, plugin_file_id *id, std::string *cause) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        if (errno == ENOENT) {
            return plugin_file_status::missing;
        }

        *cause = errno_text();
        return plugin_file_status::failed;
    }

    *id = id_of(st);
    return plugin_file_status::ok;
}

bool plugin_file_fstat(int fd, plugin_file_id *id, std::string *cause) {
    struct stat st{};

    if (::fstat(fd, &st) != 0) {
        *cause = errno_text();
        return false;
    }

    if (!S_ISREG(st.st_mode)) {
        *cause = "not a regular file";
        return false;
    }

    *id = id_of(st);
    return true;
}

plugin_file_status plugin_file_read(
    const std::string &path, std::vector<u8> *bytes, plugin_file_id *id, std::string *cause) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        if (errno == ENOENT) {
            return plugin_file_status::missing;
        }

        *cause = errno_text();
        return plugin_file_status::failed;
    }

    const auto fd_guard = scope_guard{[fd] {
        ::close(fd);
    }};

    plugin_file_id read_id;

    if (!plugin_file_fstat(fd, &read_id, cause)) {
        return plugin_file_status::failed;
    }

    bytes->clear();
    bytes->reserve(static_cast<std::size_t>(read_id.size));
    u8 buffer[16384];

    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));

        if (n < 0 && errno == EINTR) {
            continue;
        }

        if (n < 0) {
            *cause = errno_text();
            return plugin_file_status::failed;
        }

        if (n == 0) {
            break;
        }

        bytes->insert(bytes->end(), buffer, buffer + n);
    }

    // a rewrite during the read replaces the file by rename, which leaves this inode as it was
    *id = read_id;
    return plugin_file_status::ok;
}

bool plugin_file_replace(const std::string &path, std::span<const u8> bytes, std::string *cause) {
    std::string temporary = path + ".XXXXXX";
    const int fd = ::mkstemp(temporary.data()); // mode 0600

    if (fd < 0) {
        *cause = "cannot create a temporary file next to " + path + ": " + errno_text();
        return false;
    }

    bool renamed = false;
    const auto temporary_guard = scope_guard{[&temporary, &renamed] {
        if (!renamed) {
            ::unlink(temporary.c_str());
        }
    }};

    const bool written = write_all(fd, bytes) && ::fsync(fd) == 0;
    const std::string write_cause = written ? std::string{} : errno_text();

    if (::close(fd) != 0 && written) {
        *cause = "cannot write " + temporary + ": " + errno_text();
        return false;
    }

    if (!written) {
        *cause = "cannot write " + temporary + ": " + write_cause;
        return false;
    }

    if (::rename(temporary.c_str(), path.c_str()) != 0) {
        *cause = "cannot rename " + temporary + " to " + path + ": " + errno_text();
        return false;
    }

    renamed = true;

    const std::string dir = plugin_file_dir(path);
    const int dir_fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (dir_fd >= 0) {
        // ignore failed syncs on directories
        ::fsync(dir_fd);
        ::close(dir_fd);
    }

    return true;
}
