#include "core/nondumpable.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>

#include <sys/procctl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

// PROC_TRACE_CTL_DISABLE rather than its _EXEC variant, which would carry over to spawned processes
bool nondumpable_apply(std::string *error) {
    int mode = PROC_TRACE_CTL_DISABLE;
    if (::procctl(P_PID, ::getpid(), PROC_TRACE_CTL, &mode) != 0) {
        *error = fmt::format("cannot disable tracing and core dumps: {}", std::strerror(errno));
        return false;
    }
    return true;
}
