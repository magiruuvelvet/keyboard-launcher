#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// a capture split into code filter groups and search text
struct jmdict_query final {
    std::vector<std::string> codes; // of the complete groups, in order, duplicates kept
    bool open_group = false;        // a group still open at the end
    std::string open_part;          // the last part of the open group
    std::size_t open_start = 0;     // the byte offset of the open group's '('
    std::string search;             // the text outside groups
};

jmdict_query jmdict_parse_query(std::string_view capture);
