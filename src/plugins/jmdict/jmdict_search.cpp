#include "plugins/jmdict/jmdict_search.h"

#include "core/fold.h"
#include "plugins/jmdict/jmdict_text.h"

#include <algorithm>
#include <cstddef>
#include <utility>

#include <string.h>

namespace {

// tiers ordered best first
enum : u32 {
    JAPANESE_EXACT = 0,
    JAPANESE_DEINFLECTED = 1,
    JAPANESE_PREFIX = 2,
    JAPANESE_SUBSTRING = 3,
};

enum : u32 {
    LATIN_WHOLE_GLOSS = 0,
    LATIN_WHOLE_WORD = 1,
    LATIN_WORD_PREFIX = 2,
    LATIN_SUBSTRING = 3,
};

constexpr u32 ABSENT = 4;
constexpr u32 CANCEL_CHECK_INTERVAL = 4096;

u32 latin_tier(fold_tier tier) {
    switch (tier) {
        case FOLD_TIER_WHOLE_WORD:
            return LATIN_WHOLE_WORD;
        case FOLD_TIER_WORD_PREFIX:
            return LATIN_WORD_PREFIX;
        case FOLD_TIER_SUBSTRING:
            return LATIN_SUBSTRING;
        case FOLD_TIER_ABSENT:
        default:
            return ABSENT;
    }
}

struct deinflected final {
    u32 entry = 0;
    u32 length = 0;
    const std::vector<u8> *labels = nullptr;
};

std::vector<deinflected> deinflected_entries(const jmdict_words &w, const std::vector<jmdict_candidate> &candidates) {
    std::vector<deinflected> out;
    for (const jmdict_candidate &candidate : candidates) {
        const auto first = std::lower_bound(
            w.key_order.begin(), w.key_order.end(), std::string_view{candidate.form},
            [&w](u32 key, std::string_view form) {
                return jmdict_text(w.pool, w.keys[key].match) < form;
            });
        for (auto it = first; it != w.key_order.end(); ++it) {
            const jmdict_key &key = w.keys[*it];
            if (jmdict_text(w.pool, key.match) != candidate.form) {
                break;
            }
            if ((w.entries[key.entry].classes & candidate.word_class) == 0) {
                continue;
            }
            const bool known = std::any_of(out.begin(), out.end(), [&key](const deinflected &d) {
                return d.entry == key.entry;
            });
            if (!known) {
                out.push_back(deinflected{key.entry, static_cast<u32>(candidate.form.size()), &candidate.labels});
            }
        }
    }

    std::stable_sort(out.begin(), out.end(), [](const deinflected &a, const deinflected &b) {
        return a.entry < b.entry;
    });

    return out;
}

struct word_rank final {
    const jmdict_words *words = nullptr;
    u32 entry = 0;
    u32 japanese = 0;
    u32 latin = 0;
    u32 name = 0;
    u32 uncommon = 0;
    u32 sense = 0;
    u32 gloss = 0;
    u32 band = JMDICT_NONE;
    u32 length = 0;
    u32 sequence = 0;
    const std::vector<u8> *labels = nullptr;
};

bool rank_before(const word_rank &a, const word_rank &b) {
    if (a.japanese != b.japanese) {
        return a.japanese < b.japanese;
    }
    if (a.latin != b.latin) {
        return a.latin < b.latin;
    }
    if (a.name != b.name) {
        return a.name < b.name;
    }
    if (a.uncommon != b.uncommon) {
        return a.uncommon < b.uncommon;
    }
    if (a.sense != b.sense) {
        return a.sense < b.sense;
    }
    if (a.gloss != b.gloss) {
        return a.gloss < b.gloss;
    }
    if (a.band != b.band) {
        return a.band < b.band;
    }
    if (a.length != b.length) {
        return a.length < b.length;
    }
    return a.sequence < b.sequence;
}

bool has_codes(const jmdict_words &w, const jmdict_entry &entry, const std::vector<u32> &codes, bool common_only) {
    if (common_only && (entry.flags & JMDICT_ENTRY_COMMON) == 0) {
        return false;
    }
    for (const u32 code : codes) {
        bool found = false;
        for (u32 i = 0; i < entry.code_count && !found; ++i) {
            found = w.entry_codes[entry.code_first + i] == code;
        }
        if (!found) {
            return false;
        }
    }
    return true;
}

template<typename F>
void each_occurrence(const jmdict_corpus &corpus, std::string_view term, F fn) {
    if (term.empty()) {
        return;
    }
    const char *text = corpus.text.data();
    const std::size_t size = corpus.text.size();
    std::size_t record = 0;
    std::size_t from = 0;
    while (from < size) {
        const void *found = ::memmem(text + from, size - from, term.data(), term.size());
        if (found == nullptr) {
            return;
        }
        const std::size_t pos = static_cast<std::size_t>(static_cast<const char *>(found) - text);
        while (record + 1 < corpus.starts.size() && corpus.starts[record + 1] <= pos) {
            ++record;
        }
        fn(record, pos);
        from = pos + 1;
    }
}

// the best tier of term in each key
std::vector<u8> key_tiers(const jmdict_words &w, std::string_view term) {
    std::vector<u8> tiers(w.keys.size(), ABSENT);
    const jmdict_corpus &corpus = w.key_corpus;
    each_occurrence(corpus, term, [&w, &tiers, &corpus, term](std::size_t key, std::size_t pos) {
        u32 tier = JAPANESE_SUBSTRING;
        if (pos == corpus.starts[key]) {
            tier = w.keys[key].match.length == term.size() ? JAPANESE_EXACT : JAPANESE_PREFIX;
        }
        tiers[key] = static_cast<u8>(std::min<u32>(tiers[key], tier));
    });
    return tiers;
}

// the best tier of a folded term in each gloss
std::vector<u8> gloss_tiers(const jmdict_words &w, std::string_view term) {
    std::vector<u8> tiers(w.glosses.size(), ABSENT);
    const jmdict_corpus &corpus = w.gloss_corpus;
    each_occurrence(corpus, term, [&tiers, &corpus, term](std::size_t gloss, std::size_t pos) {
        const u32 tier = latin_tier(fold_occurrence_tier(corpus.text, pos, term.size()));
        tiers[gloss] = static_cast<u8>(std::min<u32>(tiers[gloss], tier));
    });
    return tiers;
}

// the best tier of a term over the entry's keys and the length of the shortest key reaching it
void japanese_tier(
    const jmdict_words &w, const jmdict_entry &entry, const std::vector<u8> &tiers, u32 *tier, u32 *length) {
    *tier = ABSENT;
    *length = 0;
    for (u32 k = entry.key_first; k < entry.key_first + entry.key_count; ++k) {
        const u32 t = tiers[k];
        const u32 size = w.keys[k].match.length;
        if (t < *tier || (t == *tier && t != ABSENT && size < *length)) {
            *tier = t;
            *length = size;
        }
    }
}

// the worst tier over the terms, each at its best gloss, and the sense and gloss of the best gloss
// a gloss ranks by the worst tier of the terms in it
u32 latin_rank(
    const jmdict_words &w, const jmdict_entry &entry, const std::vector<std::vector<u8>> &tiers,
    std::string_view joined, std::vector<u32> *best, u32 *sense_index, u32 *gloss_index) {
    best->assign(tiers.size(), ABSENT);
    u32 best_gloss = ABSENT + 1;
    *sense_index = 0;
    *gloss_index = 0;
    for (u32 s = 0; s < entry.sense_count; ++s) {
        const jmdict_sense &sense = w.senses[entry.sense_first + s];
        for (u32 g = 0; g < sense.gloss_count; ++g) {
            const u32 id = sense.gloss_first + g;
            u32 worst = 0;
            if (jmdict_text(w.pool, w.glosses[id].whole) == joined) {
                std::fill(best->begin(), best->end(), LATIN_WHOLE_GLOSS);
            } else {
                for (std::size_t t = 0; t < tiers.size(); ++t) {
                    const u32 tier = tiers[t][id];
                    (*best)[t] = std::min((*best)[t], tier);
                    worst = std::max(worst, tier);
                }
            }
            if (worst < best_gloss) {
                best_gloss = worst;
                *sense_index = s;
                *gloss_index = g;
            }
        }
    }
    return *std::max_element(best->begin(), best->end());
}

bool rank_words(
    const jmdict_words &w, bool names, const jmdict_search_request &request,
    const std::vector<std::vector<jmdict_candidate>> &candidates, const jmdict_cancel &cancel,
    std::vector<word_rank> *ranks) {
    const std::vector<u32> &codes = names ? request.name_codes : request.word_codes;
    std::vector<std::vector<deinflected>> reached;
    std::vector<std::vector<u8>> japanese_tiers;
    for (std::size_t t = 0; t < request.japanese_hira.size(); ++t) {
        reached.push_back(deinflected_entries(w, candidates[t]));
        japanese_tiers.push_back(key_tiers(w, request.japanese_hira[t]));
    }
    std::vector<std::vector<u8>> latin_tiers;
    for (const std::string &term : request.latin) {
        latin_tiers.push_back(gloss_tiers(w, term));
    }
    if (cancel.canceled()) {
        return false;
    }
    std::string joined;
    for (const std::string &term : request.latin) {
        if (!joined.empty()) {
            joined.push_back(' ');
        }
        joined.append(term);
    }

    std::vector<u32> best;
    for (u32 e = 0; e < w.entries.size(); ++e) {
        if (e % CANCEL_CHECK_INTERVAL == 0 && cancel.canceled()) {
            return false;
        }
        const jmdict_entry &entry = w.entries[e];
        if (!has_codes(w, entry, codes, request.common_only)) {
            continue;
        }
        word_rank rank;
        rank.words = &w;
        rank.name = names ? 1 : 0;
        rank.entry = e;
        bool matched = true;
        for (std::size_t t = 0; t < request.japanese_hira.size() && matched; ++t) {
            u32 tier = ABSENT;
            u32 length = 0;
            japanese_tier(w, entry, japanese_tiers[t], &tier, &length);
            if (tier > JAPANESE_DEINFLECTED) {
                const std::vector<deinflected> &d = reached[t];
                const auto it = std::lower_bound(d.begin(), d.end(), e, [](const deinflected &x, u32 entry_id) {
                    return x.entry < entry_id;
                });
                if (it != d.end() && it->entry == e) {
                    tier = JAPANESE_DEINFLECTED;
                    length = it->length;
                    if (rank.labels == nullptr) {
                        rank.labels = it->labels;
                    }
                }
            }
            matched = tier != ABSENT;
            rank.japanese = std::max(rank.japanese, tier);
            if (t == 0) {
                rank.length = length;
            }
        }
        if (matched && !request.latin.empty()) {
            rank.latin = latin_rank(w, entry, latin_tiers, joined, &best, &rank.sense, &rank.gloss);
            matched = rank.latin != ABSENT;
        }
        if (!matched) {
            continue;
        }
        rank.uncommon = (entry.flags & JMDICT_ENTRY_COMMON) != 0 ? 0 : 1;
        rank.band = entry.band;
        rank.sequence = entry.sequence;
        ranks->push_back(rank);
    }
    return true;
}

void remove_shared_names(std::vector<word_rank> *ranks, std::size_t word_count) {
    std::vector<u32> sequences;
    for (std::size_t i = 0; i < word_count; ++i) {
        sequences.push_back((*ranks)[i].sequence);
    }
    std::sort(sequences.begin(), sequences.end());
    const auto names = ranks->begin() + static_cast<std::ptrdiff_t>(word_count);
    const auto end = std::remove_if(names, ranks->end(), [&sequences](const word_rank &rank) {
        return std::binary_search(sequences.begin(), sequences.end(), rank.sequence);
    });
    ranks->erase(end, ranks->end());
}

bool search_words(
    const jmdict_search_request &request, u32 cap, const jmdict_cancel &cancel, std::vector<jmdict_word_hit> *out) {
    std::vector<std::vector<jmdict_candidate>> candidates(request.japanese_hira.size());
    for (std::size_t t = 0; t < request.japanese_hira.size(); ++t) {
        if (jmdict_ends_in_kana(request.japanese_hira[t])) {
            candidates[t] = jmdict_deinflect(request.japanese_hira[t]);
        }
    }

    std::vector<word_rank> ranks;
    if (request.words != nullptr && !rank_words(*request.words, false, request, candidates, cancel, &ranks)) {
        return false;
    }
    const std::size_t word_count = ranks.size();
    if (request.names != nullptr) {
        if (!rank_words(*request.names, true, request, candidates, cancel, &ranks)) {
            return false;
        }
        remove_shared_names(&ranks, word_count);
    }

    const std::size_t count = std::min<std::size_t>(cap, ranks.size());
    std::partial_sort(ranks.begin(), ranks.begin() + static_cast<std::ptrdiff_t>(count), ranks.end(), rank_before);
    for (std::size_t i = 0; i < count; ++i) {
        jmdict_word_hit hit;
        hit.words = ranks[i].words;
        hit.is_name = ranks[i].name != 0;
        hit.entry = ranks[i].entry;
        if (ranks[i].japanese == JAPANESE_DEINFLECTED && ranks[i].labels != nullptr) {
            hit.labels = *ranks[i].labels;
        }
        out->push_back(std::move(hit));
    }
    return true;
}

const jmdict_kanji *find_kanji(const jmdict_kanjidic &k, u32 code_point) {
    const auto it = std::lower_bound(k.kanji.begin(), k.kanji.end(), code_point, [](const jmdict_kanji &x, u32 cp) {
        return x.code_point < cp;
    });
    return it != k.kanji.end() && it->code_point == code_point ? &*it : nullptr;
}

struct kanji_rank final {
    u32 index = 0;
    u32 tier = ABSENT;
    u32 frequency = 0;
    u32 grade = 0;
    u32 code_point = 0;
};

// absent values sort last
u32 or_last(u32 value) {
    return value == 0 ? JMDICT_NONE : value;
}

bool kanji_before(const kanji_rank &a, const kanji_rank &b) {
    if (a.tier != b.tier) {
        return a.tier < b.tier;
    }
    if (or_last(a.frequency) != or_last(b.frequency)) {
        return or_last(a.frequency) < or_last(b.frequency);
    }
    if (or_last(a.grade) != or_last(b.grade)) {
        return or_last(a.grade) < or_last(b.grade);
    }
    return a.code_point < b.code_point;
}

u32 meaning_tier(
    const jmdict_kanjidic &k, const jmdict_kanji &kanji, const std::vector<std::string> &terms,
    std::string_view joined) {
    std::vector<u32> best(terms.size(), ABSENT);
    for (u32 m = 0; m < kanji.meaning_count; ++m) {
        const jmdict_gloss &meaning = k.meanings[kanji.meaning_first + m];
        if (jmdict_text(k.pool, meaning.whole) == joined) {
            return LATIN_WHOLE_GLOSS;
        }
        const std::string_view folded = jmdict_text(k.pool, meaning.folded);
        for (std::size_t t = 0; t < terms.size(); ++t) {
            best[t] = std::min(best[t], latin_tier(fold_term_tier(folded, terms[t])));
        }
    }
    return *std::max_element(best.begin(), best.end());
}

bool reading_in(const jmdict_kanjidic &k, u32 first, u32 count, const std::vector<std::string> &kana) {
    for (u32 r = 0; r < count; ++r) {
        const std::string_view match = jmdict_text(k.pool, k.readings[first + r].match);
        if (std::find(kana.begin(), kana.end(), match) != kana.end()) {
            return true;
        }
    }
    return false;
}

bool reading_matches(const jmdict_kanjidic &k, const jmdict_kanji &kanji, const std::vector<std::string> &kana) {
    return reading_in(k, kanji.on_first, kanji.on_count, kana) || reading_in(k, kanji.kun_first, kanji.kun_count, kana);
}

void search_kanji(
    const jmdict_kanjidic &k, const jmdict_search_request &request, std::vector<u32> *typed,
    std::vector<kanji_rank> *hits) {
    for (const std::string &term : request.japanese) {
        for (const char32_t c : jmdict_code_points(term)) {
            const jmdict_kanji *kanji = find_kanji(k, static_cast<u32>(c));
            if (kanji == nullptr) {
                continue;
            }
            const u32 index = static_cast<u32>(kanji - k.kanji.data());
            if (std::find(typed->begin(), typed->end(), index) == typed->end()) {
                typed->push_back(index);
            }
        }
    }

    std::vector<std::string> kana;
    for (std::size_t t = 0; t < request.japanese.size(); ++t) {
        if (jmdict_kana_only(request.japanese[t])) {
            kana.push_back(jmdict_reading_match(request.japanese_hira[t]));
        }
    }
    if (request.latin.empty() && kana.empty()) {
        return;
    }
    std::string joined;
    for (const std::string &term : request.latin) {
        if (!joined.empty()) {
            joined.push_back(' ');
        }
        joined.append(term);
    }
    for (u32 i = 0; i < k.kanji.size(); ++i) {
        if (std::find(typed->begin(), typed->end(), i) != typed->end()) {
            continue;
        }
        const jmdict_kanji &kanji = k.kanji[i];
        u32 tier = request.latin.empty() ? ABSENT : meaning_tier(k, kanji, request.latin, joined);
        if (tier != LATIN_WHOLE_GLOSS && !kana.empty() && reading_matches(k, kanji, kana)) {
            tier = LATIN_WHOLE_GLOSS;
        }
        if (tier != ABSENT) {
            hits->push_back(kanji_rank{i, tier, kanji.frequency, kanji.grade, kanji.code_point});
        }
    }
}

} // namespace

bool jmdict_search(const jmdict_search_request &request, const jmdict_cancel &cancel, jmdict_search_result *result) {
    std::vector<u32> typed;
    std::vector<kanji_rank> hits;
    if (request.kanjidic != nullptr) {
        search_kanji(*request.kanjidic, request, &typed, &hits);
    }
    if (cancel.canceled()) {
        return false;
    }

    const u32 shown_typed = std::min<u32>(static_cast<u32>(typed.size()), request.cap);
    if (!search_words(request, request.cap - shown_typed, cancel, &result->words)) {
        return false;
    }

    result->kanji.assign(typed.begin(), typed.begin() + shown_typed);
    result->kanji_first = shown_typed == 1 &&
                          request.latin.empty() &&
                          request.japanese.size() == 1 &&
                          jmdict_code_points(request.japanese[0]).size() == 1;
    const std::size_t room = request.cap - shown_typed - result->words.size();
    const std::size_t count = std::min(room, hits.size());
    std::partial_sort(hits.begin(), hits.begin() + static_cast<std::ptrdiff_t>(count), hits.end(), kanji_before);
    for (std::size_t i = 0; i < count; ++i) {
        result->kanji.push_back(hits[i].index);
    }
    return true;
}
