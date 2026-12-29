#include "core/filter.h"

#include "core/fold.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr std::size_t MAX_SEARCH_STATES = 8192;
constexpr u32 WHOLE_WORD_SHIFT = 32;

enum search_result {
    SEARCH_PLACED,
    SEARCH_NOT_PLACED,
    SEARCH_LIMIT_REACHED,
};

struct search_state final {
    u64 placed;
    u64 score;
};

struct occurrence final {
    std::size_t start;
    std::size_t end;
    std::size_t group;
    u64 score;
};

struct term_group final {
    std::string term;
    std::size_t needed;
    std::vector<occurrence> occurrences;
};

std::string_view safe_view(kbl_str str) {
    return str.ptr != nullptr ? std::string_view{str.ptr, str.len} : std::string_view{};
}

std::string_view next_term(std::string_view text, std::size_t *pos) {
    while (*pos < text.size()) {
        const std::size_t space = fold_white_space_length(text, *pos);

        if (space == 0) {
            break;
        }

        *pos += space;
    }

    const std::size_t start = *pos;

    while (*pos < text.size() && fold_white_space_length(text, *pos) == 0) {
        ++*pos;
    }

    return text.substr(start, *pos - start);
}

u64 tier_score(fold_tier tier) {
    switch (tier) {
        case FOLD_TIER_WHOLE_WORD:
            return u64{1} << WHOLE_WORD_SHIFT;
        case FOLD_TIER_WORD_PREFIX:
            return 1;
        case FOLD_TIER_SUBSTRING:
        case FOLD_TIER_ABSENT:
        default:
            return 0;
    }
}

std::vector<term_group> group_terms(std::string_view text) {
    std::vector<term_group> groups;
    std::string folded;
    std::size_t pos = 0;

    for (std::string_view term = next_term(text, &pos); !term.empty(); term = next_term(text, &pos)) {
        fold_text(term, &folded);

        const auto same = std::find_if(groups.begin(), groups.end(), [&folded](const term_group &group) {
            return group.term == folded;
        });

        if (same != groups.end()) {
            ++same->needed;
        } else {
            groups.push_back(term_group{folded, 1, {}});
        }
    }

    std::stable_sort(groups.begin(), groups.end(), [](const term_group &a, const term_group &b) {
        return a.term.size() > b.term.size();
    });

    return groups;
}

std::size_t find_occurrences(const kbl_str *fields, u32 count, std::vector<term_group> *groups) {
    std::string field;
    std::size_t offset = 0;

    for (u32 i = 0; i < count; ++i) {
        fold_text(safe_view(fields[i]), &field);

        for (std::size_t g = 0; g < groups->size(); ++g) {
            term_group &group = (*groups)[g];
            const std::size_t length = group.term.size();

            for (std::size_t start = fold_find_term(field, group.term, 0); start != std::string_view::npos;
                start = fold_find_term(field, group.term, start + 1)) {
                const u64 score = tier_score(fold_occurrence_tier(field, start, length));
                group.occurrences.push_back(occurrence{offset + start, offset + start + length, g, score});
            }
        }

        offset += field.size();
    }

    return offset;
}

bool place_longest_first(const std::vector<term_group> &groups, std::size_t text_size, u64 *score) {
    constexpr fold_tier TIERS[] = {FOLD_TIER_WHOLE_WORD, FOLD_TIER_WORD_PREFIX, FOLD_TIER_SUBSTRING};
    std::vector<u8> taken(text_size, 0);
    *score = 0;

    for (const term_group &group : groups) {
        std::size_t missing = group.needed;

        for (const fold_tier tier : TIERS) {
            for (const occurrence &o : group.occurrences) {
                if (missing == 0) {
                    break;
                }

                if (o.score != tier_score(tier)) {
                    continue;
                }

                const auto first = taken.begin() + static_cast<std::ptrdiff_t>(o.start);
                const auto last = taken.begin() + static_cast<std::ptrdiff_t>(o.end);

                if (std::find(first, last, u8{1}) != last) {
                    continue;
                }

                std::fill(first, last, u8{1});
                *score += o.score;
                --missing;
            }
        }

        if (missing != 0) {
            return false;
        }
    }

    return true;
}

void merge_states(std::vector<search_state> *states) {
    std::sort(states->begin(), states->end(), [](const search_state &a, const search_state &b) {
        return a.placed != b.placed ? a.placed < b.placed : a.score > b.score;
    });

    const auto last = std::unique(states->begin(), states->end(), [](const search_state &a, const search_state &b) {
        return a.placed == b.placed;
    });

    states->erase(last, states->end());
}

search_result place_best(const std::vector<term_group> &groups, u64 *score) {
    std::vector<occurrence> occurrences;
    std::vector<u64> strides;
    std::size_t occurrence_count = 0;
    u64 stride = 1;

    for (const term_group &group : groups) {
        occurrence_count += group.occurrences.size();
    }

    occurrences.reserve(occurrence_count);
    strides.reserve(groups.size());

    for (const term_group &group : groups) {
        if (stride > UINT64_MAX / (group.needed + 1)) {
            return SEARCH_LIMIT_REACHED;
        }

        occurrences.insert(occurrences.end(), group.occurrences.begin(), group.occurrences.end());
        strides.push_back(stride);
        stride *= group.needed + 1;
    }

    std::sort(occurrences.begin(), occurrences.end(), [](const occurrence &a, const occurrence &b) {
        return a.start < b.start;
    });

    std::vector<std::size_t> later(occurrences.size());
    std::vector<std::size_t> seen(groups.size(), 0);

    for (std::size_t i = occurrences.size(); i-- > 0;) {
        later[i] = seen[occurrences[i].group]++;
    }

    const auto missing = [&groups, &strides](u64 placed, std::size_t group) {
        const u64 needed = groups[group].needed;
        return needed - placed / strides[group] % (needed + 1);
    };

    const auto can_skip = [&occurrences, &later, &missing](u64 placed, std::size_t first, std::size_t last) {
        for (std::size_t i = first; i < last; ++i) {
            if (missing(placed, occurrences[i].group) > later[i]) {
                return false;
            }
        }

        return true;
    };

    std::vector<std::vector<search_state>> layers(occurrences.size() + 1);
    layers[0].push_back(search_state{0, 0});
    std::size_t visited = 0;

    for (std::size_t i = 0; i < occurrences.size(); ++i) {
        const occurrence &o = occurrences[i];
        std::size_t next = i + 1;

        while (next < occurrences.size() && occurrences[next].start < o.end) {
            ++next;
        }

        merge_states(&layers[i]);
        visited += layers[i].size();

        if (visited > MAX_SEARCH_STATES) {
            return SEARCH_LIMIT_REACHED;
        }

        for (const search_state &state : layers[i]) {
            if (can_skip(state.placed, i, i + 1)) {
                layers[i + 1].push_back(state);
            }

            const u64 placed = state.placed + strides[o.group];

            if (missing(state.placed, o.group) > 0 && can_skip(placed, i + 1, next)) {
                layers[next].push_back(search_state{placed, state.score + o.score});
            }
        }
    }

    if (layers.back().empty()) {
        return SEARCH_NOT_PLACED;
    }

    merge_states(&layers.back());
    *score = layers.back().front().score;

    return SEARCH_PLACED;
}

bool place_terms(std::string_view text, const kbl_str *fields, u32 count, u64 max_score, bool ranked, u64 *score) {
    std::vector<term_group> groups = group_terms(text);
    const std::size_t text_size = find_occurrences(fields, count, &groups);

    for (const term_group &group : groups) {
        if (group.occurrences.size() < group.needed) {
            return false;
        }
    }

    const bool placed = place_longest_first(groups, text_size, score);

    if (placed && (!ranked || *score == max_score)) {
        return true;
    }

    switch (place_best(groups, score)) {
        case SEARCH_PLACED:
            return true;
        case SEARCH_NOT_PLACED:
            return false;
        case SEARCH_LIMIT_REACHED:
        default:
            return placed;
    }
}

bool filter_walk(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *rank) {
    const std::string_view text = safe_view(filter);

    if (fields == nullptr) {
        count = 0;
    }

    const fold_tier enough = rank != nullptr ? FOLD_TIER_WHOLE_WORD : FOLD_TIER_SUBSTRING;
    std::string folded_term;
    std::string folded_field;
    std::size_t term_count = 0;
    std::size_t pos = 0;
    u64 score = 0;

    for (std::string_view term = next_term(text, &pos); !term.empty(); term = next_term(text, &pos)) {
        if (!str_ascii_only(term)) {
            fold_text(term, &folded_term);
            term = folded_term;
        }

        fold_tier best = FOLD_TIER_ABSENT;

        for (u32 i = 0; i < count && best < enough; ++i) {
            std::string_view field = safe_view(fields[i]);

            if (!str_ascii_only(field)) {
                fold_text(field, &folded_field);
                field = folded_field;
            }

            best = std::max(best, fold_term_tier(field, term));
        }

        if (best == FOLD_TIER_ABSENT) {
            return false;
        }

        score += tier_score(best);
        ++term_count;
    }

    if (term_count > 1 && !place_terms(text, fields, count, score, rank != nullptr, &score)) {
        return false;
    }

    if (rank != nullptr) {
        rank->whole_words = static_cast<u32>(score >> WHOLE_WORD_SHIFT);
        rank->word_prefixes = static_cast<u32>(score);
    }

    return true;
}

} // namespace

bool filter_match(kbl_str filter, const kbl_str *fields, u32 count) {
    return filter_walk(filter, fields, count, nullptr);
}

bool filter_rank(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *out) {
    kbl_filter_rank rank{};
    if (!filter_walk(filter, fields, count, &rank)) {
        return false;
    }
    if (out != nullptr) {
        *out = rank;
    }
    return true;
}
