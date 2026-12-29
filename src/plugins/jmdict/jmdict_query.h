#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

struct jmdict_query final {
    std::vector<std::string> codes;
    bool open_group = false;
    std::string open_part;
    std::size_t open_start = 0;
    std::string search;
};

jmdict_query jmdict_parse_query(std::string_view capture);
