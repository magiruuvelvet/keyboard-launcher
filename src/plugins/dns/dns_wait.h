#pragma once

#include "core/types.h"

#include <ares.h>

#include <string>
#include <vector>

// a socket c-ares has open, and whether it waits to write
struct dns_socket final {
    ares_socket_t fd;
    bool write;
};

// waits until a socket is ready, at most milliseconds and no longer than the channel's next
// timeout, and appends the events of every ready socket. an interrupted wait returns without
// events. false with the cause on failure
bool dns_wait_sockets(
    const ares_channel_t *channel, const std::vector<dns_socket> &sockets, u32 milliseconds,
    std::vector<ares_fd_events_t> *events, std::string *cause);
