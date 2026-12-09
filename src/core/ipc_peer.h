#pragma once

#include "core/types.h"

// the effective uid of a connected Unix socket's peer. false with errno set
bool ipc_peer_uid(int fd, u32 *out);
