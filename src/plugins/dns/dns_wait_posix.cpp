#include "plugins/dns/dns_wait.h"

#include "core/types.h"

#include <ares.h>
#include <poll.h>
#include <sys/time.h>

#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

bool dns_wait_sockets(
    const ares_channel_t *channel, const std::vector<dns_socket> &sockets, u32 milliseconds,
    std::vector<ares_fd_events_t> *events, std::string *cause) {
    timeval cap{};
    cap.tv_sec = static_cast<time_t>(milliseconds / 1000);
    cap.tv_usec = static_cast<suseconds_t>(milliseconds % 1000 * 1000);
    timeval next{};
    const timeval *until = ares_timeout(channel, &cap, &next);
    if (until != nullptr) {
        const u64 until_ms = static_cast<u64>(until->tv_sec) * 1000 + (static_cast<u64>(until->tv_usec) + 999) / 1000;
        milliseconds = static_cast<u32>(std::min<u64>(milliseconds, until_ms));
    }

    std::vector<pollfd> fds(sockets.size());
    for (std::size_t i = 0; i < sockets.size(); ++i) {
        fds[i].fd = sockets[i].fd;
        fds[i].events = static_cast<short>(POLLIN | (sockets[i].write ? POLLOUT : 0));
    }

    const int ready = poll(fds.data(), static_cast<nfds_t>(fds.size()), static_cast<int>(milliseconds));
    if (ready < 0) {
        if (errno == EINTR) {
            return true;
        }
        *cause = std::string{"cannot wait for the resolver sockets: "} + std::strerror(errno);
        return false;
    }

    for (const pollfd &fd : fds) {
        if (fd.revents == 0) {
            continue;
        }
        // c-ares reads errors and hangups from the socket itself
        unsigned int flags = ARES_FD_EVENT_NONE;
        if ((fd.revents & (POLLIN | POLLERR | POLLHUP)) != 0) {
            flags |= ARES_FD_EVENT_READ;
        }
        if ((fd.revents & POLLOUT) != 0) {
            flags |= ARES_FD_EVENT_WRITE;
        }
        events->push_back(ares_fd_events_t{fd.fd, flags});
    }
    return true;
}
