#pragma once

#include "core/types.h"
#include "plugins/shared/plugin_file.h"

#include <expat.h>

#include <atomic>
#include <string>

// the largest decompressed document, which bounds the time and memory one index build takes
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

// an open source file and its identity, -1 after filling failure
int jmdict_source_open(const std::string &path, plugin_file_id *id, jmdict_failure *failure);

void jmdict_source_close(int fd);

// feeds the gzip-compressed or plain document behind fd to parser, telling them apart by the gzip
// signature, and checks stop between chunks. fd stays open. false after filling failure, where a
// parser error is malformed with its line as cause
bool jmdict_source_parse(int fd, const std::atomic<bool> &stop, XML_Parser parser, jmdict_failure *failure);
