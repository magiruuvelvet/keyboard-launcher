#pragma once

#include "plugins/mpv/mpv_library.h"

#include <string>
#include <string_view>
#include <vector>

struct mpv_collator;

// the ICU collation for a BCP 47 language tag, the root collation for an empty one, with digit
// runs compared by numeric value. nullptr with cause for a malformed tag. data_locale receives the
// ICU locale whose collation data applies, "root" when ICU has none for the tag
mpv_collator *mpv_collator_open(std::string_view tag, std::string *data_locale, std::string *cause);

void mpv_collator_close(mpv_collator *collator);

// sorts videos by relative path one component at a time, so a directory's subtree stays together,
// with collation ties ordered bytewise. false with cause, leaving videos unchanged, when ICU fails
bool mpv_collator_sort(const mpv_collator *collator, std::vector<mpv_video> *videos, std::string *cause);
