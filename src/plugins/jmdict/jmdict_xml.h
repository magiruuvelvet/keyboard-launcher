#pragma once

#include "plugins/jmdict/jmdict_index.h"
#include "plugins/jmdict/jmdict_source.h"

#include <atomic>
#include <span>
#include <string>
#include <string_view>
#include <vector>

bool jmdict_parse_words(
    int fd, const std::atomic<bool> &stop, std::string_view root, std::span<const std::string> languages,
    jmdict_words *words, std::vector<std::string> *missing, jmdict_failure *failure);

bool jmdict_parse_kanjidic(
    int fd, const std::atomic<bool> &stop, std::span<const std::string> languages, jmdict_kanjidic *kanjidic,
    std::vector<std::string> *missing, jmdict_failure *failure);
