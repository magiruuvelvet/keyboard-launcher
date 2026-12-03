#include "core/ipc_peer.h"

#include <sys/types.h>
#include <unistd.h>

bool ipc_peer_uid(int fd, u32 *out) {
    uid_t uid = 0;
    gid_t gid = 0;
    if (::getpeereid(fd, &uid, &gid) != 0) {
        return false;
    }
    *out = static_cast<u32>(uid);
    return true;
}
