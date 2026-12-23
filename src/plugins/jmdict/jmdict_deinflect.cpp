#include "plugins/jmdict/jmdict_deinflect.h"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace {

// an intermediate type: a ます form that only chains further
constexpr u32 TYPE_MASU = 1u << 24;
constexpr u32 TYPE_ANY = 0xffffffff;
constexpr u32 DICTIONARY_CLASSES = TYPE_MASU - 1;

// the visited forms of one term. long terms of repeating suffixes stay far below it
constexpr std::size_t MAX_VISITED = 1024;

// replaces the suffix from by to on a form whose type intersects in, yielding a form of type out
struct rule final {
    std::string from;
    std::string to;
    u32 in = TYPE_ANY;
    u32 out = 0;
    u8 label = 0;
};

// the suffixes of one verb class, each replacing dict. an empty string skips the form, except for
// negative, which has_negative decides
struct verb final {
    u32 word_class = 0;
    std::string dict;
    bool has_negative = true;
    std::string negative;     // the stem before ない
    std::string continuative; // the stem before ます and たい
    std::string hypothetical; // the stem before ば
    std::string volitional;
    std::string te;
    std::string ta;
    std::vector<std::string> imperative;
    std::vector<std::string> potential;
    std::string passive;
    std::string causative;
    std::string causative_short;
    std::string causative_passive;
    std::string causative_passive_short;
    std::string classical_negative;
};

verb godan(
    u32 word_class, std::string_view dict, std::string_view a, std::string_view i, std::string_view e,
    std::string_view volitional, std::string_view te, std::string_view ta) {
    verb v;
    v.word_class = word_class;
    v.dict = dict;
    v.negative = a;
    v.continuative = i;
    v.hypothetical = e;
    v.volitional = volitional;
    v.te = te;
    v.ta = ta;
    v.imperative = {std::string{e}};
    v.potential = {std::string{e} + "る"};
    v.passive = std::string{a} + "れる";
    v.causative = std::string{a} + "せる";
    v.causative_short = std::string{a} + "す";
    v.causative_passive = std::string{a} + "せられる";
    // 話させられる has no short form
    if (word_class != JMDICT_CLASS_V5S) {
        v.causative_passive_short = std::string{a} + "される";
    }
    v.classical_negative = std::string{a} + "ず";
    return v;
}

// the irregular verbs, given with every suffix
verb irregular(
    u32 word_class, std::string_view dict, std::string_view negative, std::string_view continuative,
    std::string_view hypothetical, std::string_view volitional, std::string_view te, std::string_view ta) {
    verb v;
    v.word_class = word_class;
    v.dict = dict;
    v.negative = negative;
    v.continuative = continuative;
    v.hypothetical = hypothetical;
    v.volitional = volitional;
    v.te = te;
    v.ta = ta;
    return v;
}

std::vector<verb> verbs() {
    std::vector<verb> out;
    out.push_back(godan(JMDICT_CLASS_V5B, "ぶ", "ば", "び", "べ", "ぼう", "んで", "んだ"));
    out.push_back(godan(JMDICT_CLASS_V5G, "ぐ", "が", "ぎ", "げ", "ごう", "いで", "いだ"));
    out.push_back(godan(JMDICT_CLASS_V5K, "く", "か", "き", "け", "こう", "いて", "いた"));
    out.push_back(godan(JMDICT_CLASS_V5K_S, "く", "か", "き", "け", "こう", "って", "った"));
    out.push_back(godan(JMDICT_CLASS_V5M, "む", "ま", "み", "め", "もう", "んで", "んだ"));
    out.push_back(godan(JMDICT_CLASS_V5N, "ぬ", "な", "に", "ね", "のう", "んで", "んだ"));
    out.push_back(godan(JMDICT_CLASS_V5R, "る", "ら", "り", "れ", "ろう", "って", "った"));
    out.push_back(godan(JMDICT_CLASS_V5S, "す", "さ", "し", "せ", "そう", "して", "した"));
    out.push_back(godan(JMDICT_CLASS_V5T, "つ", "た", "ち", "て", "とう", "って", "った"));
    out.push_back(godan(JMDICT_CLASS_V5U, "う", "わ", "い", "え", "おう", "って", "った"));
    out.push_back(godan(JMDICT_CLASS_V5U_S, "う", "わ", "い", "え", "おう", "うて", "うた"));

    // ある negates as the separate adjective ない
    verb aru = godan(JMDICT_CLASS_V5R_I, "る", "ら", "り", "れ", "ろう", "って", "った");
    aru.has_negative = false;
    aru.classical_negative.clear();
    out.push_back(std::move(aru));

    // なさる, くださる: なさいます and the imperative なさい
    verb honorific = godan(JMDICT_CLASS_V5ARU, "る", "ら", "い", "れ", "ろう", "って", "った");
    honorific.imperative = {"い"};
    out.push_back(std::move(honorific));

    verb ichidan = irregular(JMDICT_CLASS_V1, "る", "", "", "れ", "よう", "て", "た");
    ichidan.imperative = {"ろ", "よ"};
    ichidan.potential = {"られる", "れる"};
    ichidan.passive = "られる";
    ichidan.causative = "させる";
    ichidan.causative_short = "さす";
    ichidan.causative_passive = "させられる";
    ichidan.classical_negative = "ず";
    out.push_back(std::move(ichidan));

    // 来る in kana and with its kanji, whose reading changes with the form
    verb kuru = irregular(JMDICT_CLASS_VK, "くる", "こ", "き", "くれ", "こよう", "きて", "きた");
    kuru.imperative = {"こい"};
    kuru.potential = {"こられる", "これる"};
    kuru.passive = "こられる";
    kuru.causative = "こさせる";
    kuru.causative_short = "こさす";
    kuru.causative_passive = "こさせられる";
    kuru.classical_negative = "こず";
    out.push_back(std::move(kuru));

    verb kuru_kanji = irregular(JMDICT_CLASS_VK, "来る", "来", "来", "来れ", "来よう", "来て", "来た");
    kuru_kanji.imperative = {"来い"};
    kuru_kanji.potential = {"来られる", "来れる"};
    kuru_kanji.passive = "来られる";
    kuru_kanji.causative = "来させる";
    kuru_kanji.causative_short = "来さす";
    kuru_kanji.causative_passive = "来させられる";
    kuru_kanji.classical_negative = "来ず";
    out.push_back(std::move(kuru_kanji));

    // する's potential is the separate verb できる
    verb suru = irregular(JMDICT_CLASS_VS_I, "する", "し", "し", "すれ", "しよう", "して", "した");
    suru.imperative = {"しろ", "せよ"};
    suru.passive = "される";
    suru.causative = "させる";
    suru.causative_short = "さす";
    suru.causative_passive = "させられる";
    suru.classical_negative = "せず";
    out.push_back(std::move(suru));

    // 愛する negates both as 愛さない and as 愛しない
    for (const std::string_view negative : {"さ", "し"}) {
        verb special = irregular(JMDICT_CLASS_VS_S, "する", negative, "し", "すれ", "しよう", "して", "した");
        special.imperative = {"しろ", "せよ"};
        special.passive = "される";
        special.causative = "させる";
        special.causative_passive = "させられる";
        special.classical_negative = "せず";
        out.push_back(std::move(special));
    }

    verb zuru = irregular(JMDICT_CLASS_VZ, "ずる", "じ", "じ", "ずれ", "じよう", "じて", "じた");
    zuru.imperative = {"じろ", "ぜよ"};
    zuru.passive = "ぜられる";
    zuru.causative = "じさせる";
    zuru.causative_passive = "じさせられる";
    zuru.classical_negative = "ぜず";
    out.push_back(std::move(zuru));
    return out;
}

void add(std::vector<rule> *rules, std::string from, std::string_view to, u32 in, u32 out, u8 label) {
    if (from.empty()) {
        return;
    }
    rules->push_back(rule{std::move(from), std::string{to}, in, out, label});
}

void add_verb(std::vector<rule> *rules, const verb &v) {
    const u32 c = v.word_class;
    const std::string &d = v.dict;
    add(rules, v.continuative + "ます", d, TYPE_MASU, c, JMDICT_LABEL_POLITE);
    if (v.has_negative) {
        // ない conjugates as an adjective, which includes its past and conditional
        add(rules, v.negative + "ない", d, JMDICT_CLASS_ADJ_I, c, JMDICT_LABEL_NEGATIVE);
        add(rules, v.negative + "ないで", d, TYPE_ANY, c, JMDICT_LABEL_NEGATIVE_TE);
    }
    add(rules, v.classical_negative, d, TYPE_ANY, c, JMDICT_LABEL_CLASSICAL_NEGATIVE);
    add(rules, v.ta, d, TYPE_ANY, c, JMDICT_LABEL_PAST);
    add(rules, v.te, d, TYPE_ANY, c, JMDICT_LABEL_TE);
    add(rules, v.ta + "り", d, TYPE_ANY, c, JMDICT_LABEL_TARI);
    add(rules, v.hypothetical + "ば", d, TYPE_ANY, c, JMDICT_LABEL_CONDITIONAL);
    add(rules, v.ta + "ら", d, TYPE_ANY, c, JMDICT_LABEL_CONDITIONAL);
    add(rules, v.volitional, d, TYPE_ANY, c, JMDICT_LABEL_VOLITIONAL);
    for (const std::string &form : v.imperative) {
        add(rules, form, d, TYPE_ANY, c, JMDICT_LABEL_IMPERATIVE);
    }
    // these forms conjugate further as ichidan verbs, the short causative as a godan verb
    for (const std::string &form : v.potential) {
        add(rules, form, d, JMDICT_CLASS_V1, c, JMDICT_LABEL_POTENTIAL);
    }
    add(rules, v.passive, d, JMDICT_CLASS_V1, c, JMDICT_LABEL_PASSIVE);
    add(rules, v.causative, d, JMDICT_CLASS_V1, c, JMDICT_LABEL_CAUSATIVE);
    add(rules, v.causative_short, d, JMDICT_CLASS_V5S, c, JMDICT_LABEL_CAUSATIVE);
    add(rules, v.causative_passive, d, JMDICT_CLASS_V1, c, JMDICT_LABEL_CAUSATIVE_PASSIVE);
    add(rules, v.causative_passive_short, d, JMDICT_CLASS_V1, c, JMDICT_LABEL_CAUSATIVE_PASSIVE);
    add(rules, v.continuative + "たい", d, JMDICT_CLASS_ADJ_I, c, JMDICT_LABEL_DESIRE);
    add(rules, v.te + "いる", d, JMDICT_CLASS_V1, c, JMDICT_LABEL_PROGRESSIVE);
    add(rules, v.te + "る", d, JMDICT_CLASS_V1, c, JMDICT_LABEL_PROGRESSIVE);
    add(rules, v.te + "しまう", d, JMDICT_CLASS_V5U, c, JMDICT_LABEL_COMPLETION);
    // て and で are three bytes each
    const std::string stem = v.te.substr(0, v.te.size() - 3);
    add(rules, stem + (v.te.ends_with("て") ? "ちゃう" : "じゃう"), d, JMDICT_CLASS_V5U, c, JMDICT_LABEL_COMPLETION);
}

void add_adjective(std::vector<rule> *rules, u32 c, std::string_view stem, std::string_view dict) {
    const std::string s{stem};
    add(rules, s + "かった", dict, TYPE_ANY, c, JMDICT_LABEL_PAST);
    add(rules, s + "くない", dict, JMDICT_CLASS_ADJ_I, c, JMDICT_LABEL_NEGATIVE);
    add(rules, s + "く", dict, TYPE_ANY, c, JMDICT_LABEL_ADVERB);
    add(rules, s + "くて", dict, TYPE_ANY, c, JMDICT_LABEL_TE);
    add(rules, s + "ければ", dict, TYPE_ANY, c, JMDICT_LABEL_CONDITIONAL);
    add(rules, s + "かったら", dict, TYPE_ANY, c, JMDICT_LABEL_CONDITIONAL);
    add(rules, s + "かったり", dict, TYPE_ANY, c, JMDICT_LABEL_TARI);
    add(rules, s + "さ", dict, TYPE_ANY, c, JMDICT_LABEL_NOUN);
    add(rules, s + "そう", dict, TYPE_ANY, c, JMDICT_LABEL_APPEARANCE);
}

std::vector<rule> build_rules() {
    std::vector<rule> rules;
    for (const verb &v : verbs()) {
        add_verb(&rules, v);
    }

    add(&rules, "ました", "ます", TYPE_ANY, TYPE_MASU, JMDICT_LABEL_PAST);
    add(&rules, "ません", "ます", TYPE_ANY, TYPE_MASU, JMDICT_LABEL_NEGATIVE);
    add(&rules, "ませんでした", "ません", TYPE_ANY, TYPE_MASU, JMDICT_LABEL_PAST);
    add(&rules, "ましょう", "ます", TYPE_ANY, TYPE_MASU, JMDICT_LABEL_VOLITIONAL);
    add(&rules, "まして", "ます", TYPE_ANY, TYPE_MASU, JMDICT_LABEL_TE);

    add_adjective(&rules, JMDICT_CLASS_ADJ_I, "", "い");
    // いい inflects from the stem of よい
    add_adjective(&rules, JMDICT_CLASS_ADJ_IX, "よ", "いい");
    add_adjective(&rules, JMDICT_CLASS_ADJ_IX, "よ", "よい");

    // です after any adjective form, the form left typed as an adjective of either class
    add(&rules, "です", "", TYPE_ANY, JMDICT_CLASS_ADJ_I, JMDICT_LABEL_POLITE);
    add(&rules, "です", "", TYPE_ANY, JMDICT_CLASS_ADJ_IX, JMDICT_LABEL_POLITE);
    return rules;
}

const std::vector<rule> &rules() {
    static const std::vector<rule> RULES = build_rules();
    return RULES;
}

struct node final {
    std::string form;
    u32 type = 0;
    std::vector<u8> undone; // outermost first
};

constexpr std::string_view SURU = "する";

void emit(std::vector<jmdict_candidate> *out, const node &n) {
    jmdict_candidate candidate;
    candidate.form = n.form;
    candidate.word_class = n.type;
    candidate.labels.assign(n.undone.rbegin(), n.undone.rend());
    const bool suru_class = n.type == JMDICT_CLASS_VS_I || n.type == JMDICT_CLASS_VS_S;
    if (suru_class && n.form.size() > SURU.size() && n.form.ends_with(SURU)) {
        jmdict_candidate noun = candidate;
        noun.form.resize(n.form.size() - SURU.size());
        noun.word_class = JMDICT_CLASS_VS;
        out->push_back(std::move(candidate));
        out->push_back(std::move(noun));
        return;
    }
    out->push_back(std::move(candidate));
}

} // namespace

u32 jmdict_class_of(std::string_view pos) {
    struct entry final {
        std::string_view name;
        u32 bit;
    };
    static constexpr entry CLASSES[] = {
        {"v1", JMDICT_CLASS_V1},
        {"v1-s", JMDICT_CLASS_V1},
        {"v5aru", JMDICT_CLASS_V5ARU},
        {"v5b", JMDICT_CLASS_V5B},
        {"v5g", JMDICT_CLASS_V5G},
        {"v5k", JMDICT_CLASS_V5K},
        {"v5k-s", JMDICT_CLASS_V5K_S},
        {"v5m", JMDICT_CLASS_V5M},
        {"v5n", JMDICT_CLASS_V5N},
        {"v5r", JMDICT_CLASS_V5R},
        {"v5r-i", JMDICT_CLASS_V5R_I},
        {"v5s", JMDICT_CLASS_V5S},
        {"v5t", JMDICT_CLASS_V5T},
        {"v5u", JMDICT_CLASS_V5U},
        {"v5u-s", JMDICT_CLASS_V5U_S},
        {"vk", JMDICT_CLASS_VK},
        {"vs", JMDICT_CLASS_VS},
        {"vs-i", JMDICT_CLASS_VS_I},
        {"vs-s", JMDICT_CLASS_VS_S},
        {"vz", JMDICT_CLASS_VZ},
        {"adj-i", JMDICT_CLASS_ADJ_I},
        {"adj-ix", JMDICT_CLASS_ADJ_IX},
    };
    for (const entry &e : CLASSES) {
        if (e.name == pos) {
            return e.bit;
        }
    }
    return 0;
}

std::string_view jmdict_label_text(u8 label) {
    switch (label) {
        case JMDICT_LABEL_POLITE:
            return "polite";
        case JMDICT_LABEL_NEGATIVE:
            return "negative";
        case JMDICT_LABEL_PAST:
            return "past";
        case JMDICT_LABEL_TE:
            return "te form";
        case JMDICT_LABEL_TARI:
            return "tari form";
        case JMDICT_LABEL_CONDITIONAL:
            return "conditional";
        case JMDICT_LABEL_VOLITIONAL:
            return "volitional";
        case JMDICT_LABEL_IMPERATIVE:
            return "imperative";
        case JMDICT_LABEL_POTENTIAL:
            return "potential";
        case JMDICT_LABEL_PASSIVE:
            return "passive";
        case JMDICT_LABEL_CAUSATIVE:
            return "causative";
        case JMDICT_LABEL_CAUSATIVE_PASSIVE:
            return "causative passive";
        case JMDICT_LABEL_DESIRE:
            return "desire";
        case JMDICT_LABEL_PROGRESSIVE:
            return "progressive";
        case JMDICT_LABEL_COMPLETION:
            return "completion";
        case JMDICT_LABEL_NEGATIVE_TE:
            return "negative te form";
        case JMDICT_LABEL_CLASSICAL_NEGATIVE:
            return "classical negative";
        case JMDICT_LABEL_ADVERB:
            return "adverb";
        case JMDICT_LABEL_NOUN:
            return "noun";
        case JMDICT_LABEL_APPEARANCE:
            return "appearance";
        default:
            return "inflected";
    }
}

std::vector<jmdict_candidate> jmdict_deinflect(std::string_view term) {
    std::vector<jmdict_candidate> out;
    std::vector<node> visited;
    visited.push_back(node{std::string{term}, TYPE_ANY, {}});

    // the dictionary form of a suru verb is the noun's form without inflection
    if (term.size() > SURU.size() && term.ends_with(SURU)) {
        jmdict_candidate noun;
        noun.form = term.substr(0, term.size() - SURU.size());
        noun.word_class = JMDICT_CLASS_VS;
        out.push_back(std::move(noun));
    }

    // visited doubles as the breadth-first queue
    for (std::size_t next = 0; next < visited.size() && visited.size() < MAX_VISITED; ++next) {
        // a copy, since visited grows below
        const node current = visited[next];
        for (const rule &r : rules()) {
            if ((current.type & r.in) == 0 || !current.form.ends_with(r.from)) {
                continue;
            }
            std::string form = current.form.substr(0, current.form.size() - r.from.size()) + r.to;
            if (form.empty()) {
                continue;
            }
            const bool seen = std::any_of(visited.begin(), visited.end(), [&form, &r](const node &n) {
                return n.type == r.out && n.form == form;
            });
            if (seen) {
                continue;
            }
            node reached{std::move(form), r.out, current.undone};
            reached.undone.push_back(r.label);
            if ((reached.type & DICTIONARY_CLASSES) != 0) {
                emit(&out, reached);
            }
            visited.push_back(std::move(reached));
        }
    }
    return out;
}
