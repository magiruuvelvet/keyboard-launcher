#pragma once

#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/jmdict/jmdict_index.h"
#include "plugins/jmdict/jmdict_source.h"

#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

enum jmdict_source_kind {
    JMDICT_SOURCE_WORDS,
    JMDICT_SOURCE_NAMES,
    JMDICT_SOURCE_KANJIDIC,
};

enum : u32 {
    JMDICT_BUILD_RUNNING,
    JMDICT_BUILD_READY,
    JMDICT_BUILD_FAILED,
};

struct jmdict_build final {
    jmdict_source_kind kind = JMDICT_SOURCE_WORDS;
    const kbl_host *host = nullptr;
    kbl_instance *instance = nullptr;
    std::string path;
    std::string cache_path; // empty without a private directory
    std::vector<std::string> languages;

    std::thread thread;
    std::atomic<u32> state{JMDICT_BUILD_RUNNING};
    std::atomic<bool> stop{false};
    std::unique_ptr<jmdict_words> words;
    std::unique_ptr<jmdict_kanjidic> kanjidic;
    jmdict_failure failure;
};

void jmdict_build_start(jmdict_build *build);
void jmdict_build_restart(jmdict_build *build);
void jmdict_build_stop(jmdict_build *build);
