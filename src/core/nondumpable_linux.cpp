#include "core/nondumpable.h"

#include <fmt/format.h>

#include <cerrno>
#include <cstring>

#include <sys/prctl.h>

bool nondumpable_apply(std::string *error) {
    if (::prctl(PR_SET_DUMPABLE, 0L, 0L, 0L, 0L) != 0) {
        *error = fmt::format("cannot make the process non-dumpable: {}", std::strerror(errno));
        return false;
    }
    return true;
}
