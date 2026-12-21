#pragma once

#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/jmdict/jmdict_deinflect.h"
#include "plugins/jmdict/jmdict_index.h"

#include <string>
#include <string_view>
#include <vector>

// the search terms of one query, required codes resolved to code ids
struct jmdict_search_request final {
    std::vector<std::string> japanese;      // as typed
    std::vector<std::string> japanese_hira; // katakana mapped to hiragana
    std::vector<std::string> latin;         // folded
    std::vector<u32> codes;
    bool common_only = false;
    bool kanji = true; // false with a code filter
    u32 cap = 0;
};

// labels are the deinflection labels of a deinflected match, innermost first
struct jmdict_word_hit final {
    u32 entry = 0;
    std::vector<u8> labels;
};

struct jmdict_search_result final {
    std::vector<jmdict_word_hit> words;
    std::vector<u32> kanji;   // indexes into the kanji section, typed kanji first, then hits
    bool kanji_first = false; // true for a search text of one kanji alone
};

struct jmdict_cancel final {
    const kbl_host *host = nullptr;
    kbl_instance *instance = nullptr;
    u64 generation = 0;

    bool canceled() const {
        return this->host->is_canceled(this->instance, this->generation);
    }
};

// words or kanjidic may be null. false when the generation was canceled
bool jmdict_search(
    const jmdict_words *words, const jmdict_kanjidic *kanjidic, const jmdict_search_request &request,
    const jmdict_cancel &cancel, jmdict_search_result *result);
