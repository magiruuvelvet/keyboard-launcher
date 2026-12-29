#pragma once

#include <string>
#include <string_view>
#include <vector>

std::string desktop_unescape(std::string_view value);

struct desktop_exec_fields final {
    std::string_view title;
    std::string_view icon;
    std::string_view path;
};

bool desktop_exec_argv(std::string_view value, const desktop_exec_fields &fields, std::vector<std::string> *out);
