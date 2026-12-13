#pragma once

#include "core/plugin_abi.h"
#include "core/types.h"

// the bundled-plugin filter rule: every term of filter, split on ASCII whitespace, occurs in one of
// fields, folding ASCII letters only. an empty filter matches. strings are read by length, a null
// pointer counts as empty, and null fields count as none. also the kbl_host service
bool filter_match(kbl_str filter, const kbl_str *fields, u32 count);
