#pragma once

#include "core/types.h"
#include "plugins/shared/plugin_file.h"

#include <expat.h>

#include <atomic>
#include <string>

constexpr u64 JMDICT_MAX_DOCUMENT = u64{1} << 30;

enum class jmdict_problem {
    none,
    missing,
    unreadable,
    malformed,
    too_large,
    stopped,
};

struct jmdict_failure final {
    jmdict_problem problem = jmdict_problem::none;
    std::string cause; // for the log
};

int jmdict_source_open(const std::string &path, plugin_file_id *id, jmdict_failure *failure);
void jmdict_source_close(int fd);

bool jmdict_source_parse(int fd, const std::atomic<bool> &stop, XML_Parser parser, jmdict_failure *failure);
