#pragma once

#include "core/types.h"
#include "plugin_abi.h"

bool filter_match(kbl_str filter, const kbl_str *fields, u32 count);
bool filter_rank(kbl_str filter, const kbl_str *fields, u32 count, kbl_filter_rank *out);
