#pragma once

#include "core/types.h"

#include <ares.h>

#include <string>
#include <vector>

struct dns_socket final {
    ares_socket_t fd;
    bool write;
};

bool dns_wait_sockets(
    const ares_channel_t *channel, const std::vector<dns_socket> &sockets, u32 milliseconds,
    std::vector<ares_fd_events_t> *events, std::string *cause);
