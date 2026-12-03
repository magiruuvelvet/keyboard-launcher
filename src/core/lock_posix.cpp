#include "core/lock.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>
#include <new>

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

struct host_lock final {
    int fd;
};

void lock_release::operator()(host_lock *lock) const {
    // closing the last descriptor of the open file description releases the flock
    ::close(lock->fd);
    delete lock;
}

lock_status lock_acquire(const std::string &path, lock_ptr *out, std::string *error) {
    const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        *error = fmt::format("cannot open {}: {}", path, std::strerror(errno));
        return lock_status::failed;
    }

    int rc = 0;
    while ((rc = ::flock(fd, LOCK_EX | LOCK_NB)) != 0 && errno == EINTR) {
    }
    if (rc != 0) {
        const int err = errno;
        ::close(fd);
        if (err == EWOULDBLOCK) {
            return lock_status::held;
        }
        *error = fmt::format("cannot lock {}: {}", path, std::strerror(err));
        return lock_status::failed;
    }

    out->reset(new (std::nothrow) host_lock{fd});
    if (*out == nullptr) {
        ::close(fd);
        *error = fmt::format("cannot lock {}: out of memory", path);
        return lock_status::failed;
    }
    return lock_status::acquired;
}
