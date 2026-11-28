#pragma once

#include <string_view>

// rejects overlong forms, surrogates and code points above U+10FFFF
bool utf8_valid(std::string_view text);
