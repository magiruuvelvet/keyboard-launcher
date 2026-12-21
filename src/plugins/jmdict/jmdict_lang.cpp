#include "plugins/jmdict/jmdict_lang.h"

#include "core/str.h"

#include <algorithm>
#include <string_view>
#include <utility>

namespace {

struct language_codes final {
    std::string_view iso1;
    std::string_view bibliographic; // ISO 639-2/B
    std::string_view terminology;   // ISO 639-2/T, equal to /B for most languages
};

// the languages of JMdict and KANJIDIC2 glosses and meanings, plus every language whose /B and /T
// codes differ, which lets a three-letter tag in either form find its JMdict code
constexpr language_codes LANGUAGES[] = {
    {"af", "afr", "afr"},
    {"ar", "ara", "ara"},
    {"bo", "tib", "bod"},
    {"cs", "cze", "ces"},
    {"cy", "wel", "cym"},
    {"da", "dan", "dan"},
    {"de", "ger", "deu"},
    {"el", "gre", "ell"},
    {"en", "eng", "eng"},
    {"eo", "epo", "epo"},
    {"es", "spa", "spa"},
    {"eu", "baq", "eus"},
    {"fa", "per", "fas"},
    {"fi", "fin", "fin"},
    {"fr", "fre", "fra"},
    {"he", "heb", "heb"},
    {"hi", "hin", "hin"},
    {"hu", "hun", "hun"},
    {"hy", "arm", "hye"},
    {"id", "ind", "ind"},
    {"is", "ice", "isl"},
    {"it", "ita", "ita"},
    {"ja", "jpn", "jpn"},
    {"ka", "geo", "kat"},
    {"ko", "kor", "kor"},
    {"mi", "mao", "mri"},
    {"mk", "mac", "mkd"},
    {"ms", "may", "msa"},
    {"my", "bur", "mya"},
    {"nl", "dut", "nld"},
    {"no", "nor", "nor"},
    {"pl", "pol", "pol"},
    {"pt", "por", "por"},
    {"ro", "rum", "ron"},
    {"ru", "rus", "rus"},
    {"sk", "slo", "slk"},
    {"sl", "slv", "slv"},
    {"sq", "alb", "sqi"},
    {"sv", "swe", "swe"},
    {"th", "tha", "tha"},
    {"tr", "tur", "tur"},
    {"uk", "ukr", "ukr"},
    {"vi", "vie", "vie"},
    {"zh", "chi", "zho"},
};

std::string primary_subtag(std::string_view tag) {
    std::string out;
    for (const char c : tag) {
        if (c == '-' || c == '_') {
            break;
        }
        out.push_back(str_ascii_lower(c));
    }
    return out;
}

void add_unique(std::vector<std::string> *list, std::string code) {
    if (!code.empty() && std::find(list->begin(), list->end(), code) == list->end()) {
        list->push_back(std::move(code));
    }
}

} // namespace

jmdict_languages jmdict_resolve_languages(std::span<const std::string> tags) {
    jmdict_languages out;
    for (const std::string &tag : tags) {
        const std::string subtag = primary_subtag(tag);
        const language_codes *found = nullptr;
        for (const language_codes &codes : LANGUAGES) {
            if (subtag == codes.iso1 || subtag == codes.bibliographic || subtag == codes.terminology) {
                found = &codes;
                break;
            }
        }
        add_unique(&out.jmdict, found != nullptr ? std::string{found->bibliographic} : subtag);
        add_unique(&out.kanjidic, found != nullptr ? std::string{found->iso1} : subtag);
    }
    add_unique(&out.jmdict, "eng");
    add_unique(&out.kanjidic, "en");
    return out;
}
