#include "plugins/jmdict/jmdict_query.h"

#include "core/fold.h"

#include <utility>

namespace {

// the parts of a group's content, split on commas and White_Space, empty ones dropped.
// open_part is the part the content ends in, empty after a trailing separator
std::vector<std::string> group_parts(std::string_view content, std::string *open_part) {
    std::vector<std::string> parts;
    std::string current;
    std::size_t pos = 0;
    while (pos < content.size()) {
        const std::size_t space = fold_white_space_length(content, pos);
        if (content[pos] == ',' || space != 0) {
            if (!current.empty()) {
                parts.push_back(std::move(current));
                current.clear();
            }
            pos += space != 0 ? space : 1;
            continue;
        }
        current.push_back(content[pos]);
        ++pos;
    }
    if (open_part != nullptr) {
        *open_part = current;
    }
    if (!current.empty()) {
        parts.push_back(std::move(current));
    }
    return parts;
}

} // namespace

jmdict_query jmdict_parse_query(std::string_view capture) {
    jmdict_query out;
    std::size_t pos = 0;
    while (pos < capture.size()) {
        if (capture[pos] != '(') {
            out.search.push_back(capture[pos]);
            ++pos;
            continue;
        }
        const std::size_t close = capture.find(')', pos + 1);
        if (close == std::string_view::npos) {
            out.open_group = true;
            out.open_start = pos;
            group_parts(capture.substr(pos + 1), &out.open_part);
            break;
        }
        for (std::string &part : group_parts(capture.substr(pos + 1, close - pos - 1), nullptr)) {
            out.codes.push_back(std::move(part));
        }
        pos = close + 1;
    }
    return out;
}
