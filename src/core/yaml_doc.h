#pragma once

#include "core/config.h"
#include "core/plugin_abi.h"
#include "core/types.h"

#include <string>
#include <string_view>

// the configuration's parse rules except unknown keys. nullptr with the first error when the
// source exceeds KBL_MAX_YAML_SOURCE, has a syntax error or breaks a rule
kbl_yaml_doc *yaml_doc_parse(std::string_view source, config_diagnostic *error);

// a missing or unreadable file, or one above KBL_MAX_YAML_SOURCE, is an error without a line
kbl_yaml_doc *yaml_doc_load(const std::string &path, config_diagnostic *error);

// ignores nullptr
void yaml_doc_free(kbl_yaml_doc *doc);

// copies error into the ABI's fixed-size form, cut to fit. ignores a null out
void yaml_doc_error(const config_diagnostic &error, kbl_yaml_error *out);

// false for a null argument or an id outside the document
bool yaml_doc_node(const kbl_yaml_doc *doc, u32 id, kbl_yaml_node *out);
