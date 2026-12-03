#include "core/lock.h"
#include "core/paths.h"

#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <string>

TEST_CASE("lock: one holder at a time", "[lock]") {
    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "lock");
    std::string error;

    lock_ptr first;
    REQUIRE(lock_acquire(path, &first, &error) == lock_status::acquired);
    REQUIRE(first != nullptr);

    // flock conflicts between two opens of the file even within one process
    lock_ptr second;
    CHECK(lock_acquire(path, &second, &error) == lock_status::held);
    CHECK(second == nullptr);

    first.reset();
    CHECK(lock_acquire(path, &second, &error) == lock_status::acquired);
}

TEST_CASE("lock: a missing directory fails", "[lock]") {
    const test_scratch_dir scratch;
    lock_ptr lock;
    std::string error;
    CHECK(lock_acquire(paths_join(scratch.path, "missing/lock"), &lock, &error) == lock_status::failed);
    CHECK(error.starts_with("cannot open "));
}
