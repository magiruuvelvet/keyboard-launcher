#pragma once

#include <memory>
#include <string>

// an exclusive advisory lock on a file, held until released or until the process exits
struct host_lock;

struct lock_release final {
    void operator()(host_lock *lock) const;
};

using lock_ptr = std::unique_ptr<host_lock, lock_release>;

enum class lock_status {
    acquired,
    held, // by another open of the file, in this process or another
    failed,
};

// creates path with mode 0600 if missing and locks it without blocking. out is set only when
// acquired; error is set only when failed
lock_status lock_acquire(const std::string &path, lock_ptr *out, std::string *error);
