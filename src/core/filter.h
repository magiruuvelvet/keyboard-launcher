#pragma once

#include "core/types.h"
#include "plugin_abi.h"

// the bundled-plugin filter rule: every term of filter, split on White_Space characters, occurs in
// one of fields after Unicode simple case folding. an empty filter matches. strings are read by
// length, a null pointer counts as empty, and null fields count as none. also the kbl_host service
bool filter_match(kbl_str filter, const kbl_str *fields, u32 count);

// filter_match, plus the terms counted by the tier of their best occurrence. out is filled only on
// a match and may be null. also the kbl_host service
bool filter_rank(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *out);
