#pragma once

#include <cstddef>
#include <string>
#include <vector>

// the translated "<count> problem" or "<count> problems"
std::string diagnostics_header(std::size_t count);

// replaces list with replacement and logs each new entry
void diagnostics_replace(std::vector<std::string> *list, std::vector<std::string> replacement);

// appends message to list and logs it
void diagnostics_add(std::vector<std::string> *list, std::string message);
