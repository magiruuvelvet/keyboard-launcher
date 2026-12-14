#pragma once

#include <string>
#include <string_view>
#include <vector>

// a string value with \s, \n, \t, \r and \\ undone. any other backslash stays with its character
std::string desktop_unescape(std::string_view value);

// what the field codes of a command line expand to
struct desktop_exec_fields final {
    std::string_view title;
    std::string_view icon; // the unescaped Icon value, empty when missing
    std::string_view path; // the entry's path
};

// the argv of an Exec value as it stands in the file, string escapes included. false for an
// invalid command line, out is then unspecified
bool desktop_exec_argv(std::string_view value, const desktop_exec_fields &fields, std::vector<std::string> *out);
