#pragma once

#include "core/types.h"
#include "plugins/kiten/kiten_format.h"

#include <string>
#include <string_view>
#include <vector>

// the only interface to libkiten, which keeps Qt out of every other translation unit. every call
// is serialized across all instances

struct kiten_dict;

enum class kiten_open_status {
    ok,
    no_dictionary,   // no kiten/edict
    no_deinflection, // no readable kiten/vconj
    refused,         // libkiten can't load kiten/edict
};

// Kiten's EDICT file, located as the Kiten application does: kiten/edict in the generic data
// locations, next to the deinflection data kiten/vconj that libkiten loads with it. path receives
// the dictionary found, empty when there is none. null unless status is ok
kiten_dict *kiten_dict_open(std::string *path, kiten_open_status *status);

void kiten_dict_close(kiten_dict *dict);

// the entries matching query at the beginning of a field, in libkiten's order, at most cap of them.
// entries without a word, and entries repeating an earlier key, are skipped
std::vector<kiten_entry> kiten_dict_search(kiten_dict *dict, std::string_view query, u32 cap);
