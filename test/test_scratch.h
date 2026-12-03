#pragma once

#include "core/paths.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

#include <unistd.h>

// a fresh directory under TMPDIR, removed with its contents on scope exit
struct test_scratch_dir final {
    std::string base;
    std::string path;

    explicit test_scratch_dir() {
        const char *tmp = std::getenv("TMPDIR");
        this->base = tmp != nullptr && tmp[0] == '/' ? tmp : "/tmp";
        std::string pattern = paths_join(this->base, "kbl-test-XXXXXX");
        REQUIRE(::mkdtemp(pattern.data()) != nullptr);
        this->path = pattern;
    }

    ~test_scratch_dir() {
        std::string error;
        paths_remove_tree(this->base, this->path, &error);
    }

    test_scratch_dir(const test_scratch_dir &) = delete;
    test_scratch_dir &operator=(const test_scratch_dir &) = delete;
};

inline void test_write_file(const std::string &path, std::string_view content) {
    std::FILE *file = std::fopen(path.c_str(), "wb");
    REQUIRE(file != nullptr);
    REQUIRE(std::fwrite(content.data(), 1, content.size(), file) == content.size());
    std::fclose(file);
}
