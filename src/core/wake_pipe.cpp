#include "core/wake.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>
#include <new>

#include <fcntl.h>
#include <unistd.h>

struct wake final {
    int read_fd;
    int write_fd;
};

void wake_close::operator()(wake *w) const {
    ::close(w->read_fd);
    ::close(w->write_fd);
    delete w;
}

namespace {

bool configure(int fd) {
    const int flags = ::fcntl(fd, F_GETFL);
    return flags >= 0 && ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0 && ::fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
}

} // namespace

wake_ptr wake_open(std::string *error) {
    int fds[2];
    if (::pipe(fds) != 0) {
        *error = fmt::format("cannot create pipe: {}", std::strerror(errno));
        return nullptr;
    }
    if (!configure(fds[0]) || !configure(fds[1])) {
        *error = fmt::format("cannot configure pipe: {}", std::strerror(errno));
        ::close(fds[0]);
        ::close(fds[1]);
        return nullptr;
    }

    wake_ptr w{new (std::nothrow) wake{fds[0], fds[1]}};
    if (w == nullptr) {
        ::close(fds[0]);
        ::close(fds[1]);
        *error = "cannot create pipe: out of memory";
    }
    return w;
}

int wake_fd(const wake *w) {
    return w->read_fd;
}

void wake_signal(wake *w) {
    // EAGAIN means the pipe is full, which still polls readable
    const char byte = 1;
    while (::write(w->write_fd, &byte, 1) < 0 && errno == EINTR) {
    }
}

void wake_clear(wake *w) {
    char buffer[64];
    for (;;) {
        const ssize_t got = ::read(w->read_fd, buffer, sizeof(buffer));
        if (got > 0 || (got < 0 && errno == EINTR)) {
            continue;
        }
        return;
    }
}
