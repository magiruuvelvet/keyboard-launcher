#include "plugins/totp/totp_file.h"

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

totp_file_id id_of(const struct stat &st) {
    totp_file_id id;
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

totp_file_status totp_file_stat(const std::string &path, totp_file_id *id, std::string *cause) {
    struct stat st{};
    if (::stat(path.c_str(), &st) != 0) {
        if (errno == ENOENT) {
            return totp_file_status::missing;
        }

        *cause = errno_text();
        return totp_file_status::failed;
    }

    *id = id_of(st);
    return totp_file_status::ok;
}

totp_file_status totp_file_read(const std::string &path, std::vector<u8> *bytes, totp_file_id *id, std::string *cause) {
    const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        if (errno == ENOENT) {
            return totp_file_status::missing;
        }
        *cause = errno_text();
        return totp_file_status::failed;
    }

    const auto fd_guard = scope_guard{[fd] {
        ::close(fd);
    }};

    struct stat st{};
    if (::fstat(fd, &st) != 0) {
        *cause = errno_text();
        return totp_file_status::failed;
    }

    if (!S_ISREG(st.st_mode)) {
        *cause = "not a regular file";
        return totp_file_status::failed;
    }

    bytes->clear();
    u8 buffer[16384];

    for (;;) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));

        if (n < 0 && errno == EINTR) {
            continue;
        }

        if (n < 0) {
            *cause = errno_text();
            return totp_file_status::failed;
        }

        if (n == 0) {
            break;
        }

        bytes->insert(bytes->end(), buffer, buffer + n);
    }

    // a rewrite during the read replaces the file by rename, which leaves this inode as it was
    *id = id_of(st);
    return totp_file_status::ok;
}

bool totp_file_replace(const std::string &path, std::span<const u8> bytes, std::string *cause) {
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

    const std::string dir = totp_file_dir(path);
    const int dir_fd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);

    if (dir_fd < 0) {
        *cause = "cannot open " + dir + " to sync it: " + errno_text();
        return false;
    }

    const bool synced = ::fsync(dir_fd) == 0;
    const std::string sync_cause = synced ? std::string{} : errno_text();
    ::close(dir_fd);

    if (!synced) {
        *cause = "cannot sync " + dir + ": " + sync_cause;
        return false;
    }

    return true;
}
