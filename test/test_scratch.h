#pragma once

#include "core/paths.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <dirent.h>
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

// polls for a file another process creates, false after timeout_ms
inline bool test_wait_for_file(const std::string &path, int timeout_ms) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{timeout_ms};
    while (::access(path.c_str(), F_OK) != 0) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    return true;
}

// the entry names of a directory without "." and "..", sorted. false when it can't be read
inline bool test_list_dir(const std::string &path, std::vector<std::string> *names) {
    names->clear();
    DIR *dir = ::opendir(path.c_str());
    if (dir == nullptr) {
        return false;
    }
    while (const dirent *entry = ::readdir(dir)) {
        const std::string_view name = entry->d_name;
        if (name != "." && name != "..") {
            names->emplace_back(name);
        }
    }
    ::closedir(dir);
    std::sort(names->begin(), names->end());
    return true;
}

// the whole file, or nullopt when it can't be read
inline std::optional<std::string> test_read_file(const std::string &path) {
    std::FILE *file = std::fopen(path.c_str(), "rb");
    if (file == nullptr) {
        return std::nullopt;
    }
    std::string out;
    char buffer[4096];
    std::size_t n = 0;
    while ((n = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
        out.append(buffer, n);
    }
    std::fclose(file);
    return out;
}
