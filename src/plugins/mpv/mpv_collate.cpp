#include "plugins/mpv/mpv_collate.h"

#include "core/types.h"

#include <unicode/ucol.h>
#include <unicode/uloc.h>
#include <unicode/ustring.h>
#include <unicode/utypes.h>

#include <algorithm>
#include <cstddef>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct mpv_collator final {
    UCollator *collator;
};

namespace {

constexpr UChar32 REPLACEMENT_CHARACTER = 0xFFFD;

struct key_buffers final {
    std::vector<UChar> utf16;
    std::vector<u8> key;
};

// appends the sort key of one path component with its terminating zero. ICU sort keys hold no
// other zero byte, which makes the concatenated keys of a path compare component by component
bool append_component_key(
    const UCollator *collator, std::string_view component, key_buffers *buffers, std::string *out, std::string *cause) {
    // ill-formed bytes become one U+FFFD each, which never yields more code units than bytes
    buffers->utf16.resize(std::max<std::size_t>(component.size(), 1));
    UErrorCode status = U_ZERO_ERROR;
    int32_t length = 0;
    u_strFromUTF8WithSub(
        buffers->utf16.data(), static_cast<int32_t>(buffers->utf16.size()), &length, component.data(),
        static_cast<int32_t>(component.size()), REPLACEMENT_CHARACTER, nullptr, &status);
    if (U_FAILURE(status)) {
        *cause = std::string{"cannot convert a file name to UTF-16: "} + u_errorName(status);
        return false;
    }

    for (;;) {
        const int32_t needed = ucol_getSortKey(
            collator, buffers->utf16.data(), length, buffers->key.data(), static_cast<int32_t>(buffers->key.size()));
        if (needed <= 0) {
            *cause = "cannot compute a collation key";
            return false;
        }
        if (static_cast<std::size_t>(needed) <= buffers->key.size()) {
            // key bytes go into a string, whose comparison orders chars as unsigned bytes
            out->append(reinterpret_cast<const char *>(buffers->key.data()), static_cast<std::size_t>(needed));
            return true;
        }
        buffers->key.resize(static_cast<std::size_t>(needed));
    }
}

bool path_key(
    const UCollator *collator, std::string_view path, key_buffers *buffers, std::string *out, std::string *cause) {
    std::size_t start = 0;
    for (;;) {
        const std::size_t slash = path.find('/', start);
        const std::string_view component = path.substr(start, slash == std::string_view::npos ? slash : slash - start);
        if (!append_component_key(collator, component, buffers, out, cause)) {
            return false;
        }
        if (slash == std::string_view::npos) {
            return true;
        }
        start = slash + 1;
    }
}

} // namespace

mpv_collator *mpv_collator_open(std::string_view tag, std::string *data_locale, std::string *cause) {
    const std::string tag_z{tag};
    char locale[ULOC_FULLNAME_CAPACITY];
    int32_t parsed = 0;
    UErrorCode status = U_ZERO_ERROR;
    uloc_forLanguageTag(tag_z.c_str(), locale, sizeof(locale), &parsed, &status);

    // a partial parse or an embedded NUL leaves part of the tag unread
    if (U_FAILURE(status) ||
        status == U_STRING_NOT_TERMINATED_WARNING ||
        static_cast<std::size_t>(parsed) != tag.size()) {
        *cause = "collation \"" + tag_z + "\" is not a well-formed language tag";
        return nullptr;
    }

    status = U_ZERO_ERROR;
    UCollator *collator = ucol_open(locale, &status);
    if (U_FAILURE(status)) {
        *cause = "cannot open the collation for \"" + tag_z + "\": " + u_errorName(status);
        return nullptr;
    }

    status = U_ZERO_ERROR;
    const char *actual = ucol_getLocaleByType(collator, ULOC_ACTUAL_LOCALE, &status);
    *data_locale = U_FAILURE(status) || actual == nullptr || actual[0] == '\0' ? "root" : actual;

    status = U_ZERO_ERROR;
    ucol_setAttribute(collator, UCOL_NUMERIC_COLLATION, UCOL_ON, &status);
    if (U_FAILURE(status)) {
        *cause = std::string{"cannot enable numeric collation: "} + u_errorName(status);
        ucol_close(collator);
        return nullptr;
    }

    mpv_collator *out = new (std::nothrow) mpv_collator{collator};
    if (out == nullptr) {
        *cause = "out of memory";
        ucol_close(collator);
    }
    return out;
}

void mpv_collator_close(mpv_collator *collator) {
    if (collator == nullptr) {
        return;
    }
    ucol_close(collator->collator);
    delete collator;
}

bool mpv_collator_sort(const mpv_collator *collator, std::vector<mpv_video> *videos, std::string *cause) {
    std::vector<std::string> keys(videos->size());
    key_buffers buffers;
    for (std::size_t i = 0; i < keys.size(); ++i) {
        if (!path_key(collator->collator, (*videos)[i].path, &buffers, &keys[i], cause)) {
            return false;
        }
    }

    std::vector<u32> order(videos->size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        order[i] = static_cast<u32>(i);
    }

    const std::vector<mpv_video> &unsorted = *videos;
    std::sort(order.begin(), order.end(), [&keys, &unsorted](u32 a, u32 b) {
        const int compared = keys[a].compare(keys[b]);
        return compared != 0 ? compared < 0 : unsorted[a].path < unsorted[b].path;
    });

    std::vector<mpv_video> sorted;
    sorted.reserve(videos->size());
    for (const u32 i : order) {
        sorted.push_back(std::move((*videos)[i]));
    }
    *videos = std::move(sorted);
    return true;
}
