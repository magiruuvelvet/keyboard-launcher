#include "core/ipc_peer.h"

#include <sys/socket.h>

bool ipc_peer_uid(int fd, u32 *out) {
    ucred cred{};
    socklen_t size = sizeof(cred);
    if (::getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &size) != 0) {
        return false;
    }
    *out = static_cast<u32>(cred.uid);
    return true;
}
