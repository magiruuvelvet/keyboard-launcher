#pragma once

#include <memory>
#include <string>

// a descriptor that polls readable once signaled, until cleared
struct wake;

struct wake_close final {
    void operator()(wake *w) const;
};

using wake_ptr = std::unique_ptr<wake, wake_close>;

// nullptr with error when the descriptor can't be created
wake_ptr wake_open(std::string *error);

int wake_fd(const wake *w);

// any thread; never blocks
void wake_signal(wake *w);

// consumes every pending signal; never blocks
void wake_clear(wake *w);
