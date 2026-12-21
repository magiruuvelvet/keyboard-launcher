#pragma once

#include "plugins/jmdict/jmdict_index.h"
#include "plugins/jmdict/jmdict_source.h"

#include <atomic>
#include <span>
#include <string>
#include <vector>

// both parse the document behind fd for the resolved languages, in order of preference, and fill
// missing with the languages that have no data in it. false after filling failure

bool jmdict_parse_words(
    int fd, const std::atomic<bool> &stop, std::span<const std::string> languages, jmdict_words *words,
    std::vector<std::string> *missing, jmdict_failure *failure);

bool jmdict_parse_kanjidic(
    int fd, const std::atomic<bool> &stop, std::span<const std::string> languages, jmdict_kanjidic *kanjidic,
    std::vector<std::string> *missing, jmdict_failure *failure);
