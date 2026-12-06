#pragma once

#include "core/host.h"

#include <span>

// the host-internal sources "quit", "reload" and "help", for host_params.builtins
std::span<const host_builtin> builtin_table();
