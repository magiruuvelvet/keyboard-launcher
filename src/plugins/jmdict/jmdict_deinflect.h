#pragma once

#include "core/types.h"

#include <string>
#include <string_view>
#include <vector>

// the JMdict word classes deinflection knows, as bits of jmdict_entry.classes
enum : u32 {
    JMDICT_CLASS_V1 = 1u << 0,
    JMDICT_CLASS_V5ARU = 1u << 1,
    JMDICT_CLASS_V5B = 1u << 2,
    JMDICT_CLASS_V5G = 1u << 3,
    JMDICT_CLASS_V5K = 1u << 4,
    JMDICT_CLASS_V5K_S = 1u << 5,
    JMDICT_CLASS_V5M = 1u << 6,
    JMDICT_CLASS_V5N = 1u << 7,
    JMDICT_CLASS_V5R = 1u << 8,
    JMDICT_CLASS_V5R_I = 1u << 9,
    JMDICT_CLASS_V5S = 1u << 10,
    JMDICT_CLASS_V5T = 1u << 11,
    JMDICT_CLASS_V5U = 1u << 12,
    JMDICT_CLASS_V5U_S = 1u << 13,
    JMDICT_CLASS_VK = 1u << 14,
    JMDICT_CLASS_VS = 1u << 15,
    JMDICT_CLASS_VS_I = 1u << 16,
    JMDICT_CLASS_VS_S = 1u << 17,
    JMDICT_CLASS_VZ = 1u << 18,
    JMDICT_CLASS_ADJ_I = 1u << 19,
    JMDICT_CLASS_ADJ_IX = 1u << 20,
};

enum : u8 {
    JMDICT_LABEL_POLITE,
    JMDICT_LABEL_NEGATIVE,
    JMDICT_LABEL_PAST,
    JMDICT_LABEL_TE,
    JMDICT_LABEL_TARI,
    JMDICT_LABEL_CONDITIONAL,
    JMDICT_LABEL_VOLITIONAL,
    JMDICT_LABEL_IMPERATIVE,
    JMDICT_LABEL_POTENTIAL,
    JMDICT_LABEL_PASSIVE,
    JMDICT_LABEL_CAUSATIVE,
    JMDICT_LABEL_CAUSATIVE_PASSIVE,
    JMDICT_LABEL_DESIRE,
    JMDICT_LABEL_PROGRESSIVE,
    JMDICT_LABEL_COMPLETION,
    JMDICT_LABEL_NEGATIVE_TE,
    JMDICT_LABEL_CLASSICAL_NEGATIVE,
    JMDICT_LABEL_ADVERB,
    JMDICT_LABEL_NOUN,
    JMDICT_LABEL_APPEARANCE,
    JMDICT_LABEL_COUNT,
};

// the class bit of a JMdict pos entity name, 0 for a class deinflection doesn't know. v1-s counts
// as v1, whose rules cover all of its forms but the imperative
u32 jmdict_class_of(std::string_view pos);

// the untranslated source text of a label
std::string_view jmdict_label_text(u8 label);

// form is a dictionary form of class, a single class bit. labels hold the undone rules, innermost
// first
struct jmdict_candidate final {
    std::string form;
    u32 word_class = 0;
    std::vector<u8> labels;
};

// the candidates of a hiragana term in breadth-first order, which puts shorter chains first. the
// term itself is no candidate
std::vector<jmdict_candidate> jmdict_deinflect(std::string_view term);
