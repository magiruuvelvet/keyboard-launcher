#include "core/wake.h"

#include "core/types.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>
#include <new>

#include <sys/eventfd.h>
#include <unistd.h>

struct wake final {
    int fd;
};

void wake_close::operator()(wake *w) const {
    ::close(w->fd);
    delete w;
}

wake_ptr wake_open(std::string *error) {
    const int fd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (fd < 0) {
        *error = fmt::format("cannot create eventfd: {}", std::strerror(errno));
        return nullptr;
    }

    wake_ptr w{new (std::nothrow) wake{fd}};
    if (w == nullptr) {
        ::close(fd);
        *error = "cannot create eventfd: out of memory";
    }
    return w;
}

int wake_fd(const wake *w) {
    return w->fd;
}

void wake_signal(wake *w) {
    // EAGAIN means the counter is saturated, which still polls readable
    const u64 one = 1;
    while (::write(w->fd, &one, sizeof(one)) < 0 && errno == EINTR) {
    }
}

void wake_clear(wake *w) {
    u64 count = 0;
    while (::read(w->fd, &count, sizeof(count)) < 0 && errno == EINTR) {
    }
}
