#include "core/config.h"
#include "core/paths.h"
#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"
#include "core/yaml_doc.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>
#include <fmt/format.h>

#include <memory>
#include <string>
#include <string_view>

namespace {

struct doc_free final {
    void operator()(kbl_yaml_doc *doc) const {
        yaml_doc_free(doc);
    }
};

using doc_ptr = std::unique_ptr<kbl_yaml_doc, doc_free>;

kbl_yaml_node node_at(const kbl_yaml_doc *doc, u32 id) {
    kbl_yaml_node node{};
    REQUIRE(yaml_doc_node(doc, id, &node));
    return node;
}

// flow-style rendering, every node followed by @line. scalars are quoted, null is ~. a mapping
// entry's line is its key's, and a value without any text takes its parent's
std::string dump(const kbl_yaml_doc *doc, u32 id) {
    const kbl_yaml_node node = node_at(doc, id);
    CHECK(node.key.ptr[node.key.len] == '\0');
    CHECK(node.scalar.ptr[node.scalar.len] == '\0');

    std::string out;
    switch (node.kind) {
        case KBL_YAML_SCALAR:
            out = fmt::format("'{}'", str_view(node.scalar));
            break;
        case KBL_YAML_SEQUENCE:
        case KBL_YAML_MAPPING: {
            const bool map = node.kind == KBL_YAML_MAPPING;
            out = map ? "{" : "[";
            for (u32 i = 0; i < node.count; ++i) {
                const u32 child = node.first_child + i;
                if (i != 0) {
                    out += ", ";
                }
                if (map) {
                    out += fmt::format("{}: ", str_view(node_at(doc, child).key));
                }
                out += dump(doc, child);
            }
            out += map ? "}" : "]";
            break;
        }
        case KBL_YAML_NULL:
        default:
            out = "~";
            break;
    }
    return fmt::format("{}@{}", out, node.line);
}

std::string dump(std::string_view source) {
    config_diagnostic error;
    const doc_ptr doc{yaml_doc_parse(source, &error)};
    INFO(error.message);
    REQUIRE(doc != nullptr);
    return dump(doc.get(), 0);
}

config_diagnostic failure(std::string_view source) {
    config_diagnostic error;
    const doc_ptr doc{yaml_doc_parse(source, &error)};
    CHECK(doc == nullptr);
    return error;
}

} // namespace

TEST_CASE("yaml doc: tree in document order with lines", "[yaml_doc]") {
    CHECK(
        dump(
            "name: a\n"
            "list:\n"
            "  - x\n"
            "  - ''\n"
            "  - ~\n"
            "  -\n"
            "empty: {}\n"
            "unknown: 1\n") == "{name: 'a'@1, list: ['x'@3, ''@4, ~@5, ~@2]@2, empty: {}@7, unknown: '1'@8}@1");
}

TEST_CASE("yaml doc: empty sources are a null root", "[yaml_doc]") {
    for (const std::string_view source : {"", "# only a comment\n", "---\n", "~\n"}) {
        INFO(source);
        CHECK(dump(source).starts_with("~@"));
    }
}

TEST_CASE("yaml doc: anchors, aliases and merge keys are resolved", "[yaml_doc]") {
    CHECK(
        dump(
            "base: &b {x: 1}\n"
            "copy: *b\n"
            "merged:\n"
            "  <<: *b\n"
            "  y: 2\n") == "{base: {x: '1'@1}@1, copy: {x: '1'@1}@2, merged: {x: '1'@1, y: '2'@5}@3}@1");
}

TEST_CASE("yaml doc: rule violations return the first error", "[yaml_doc]") {
    config_diagnostic error = failure("a: 1\nb:\n  c: 1\n  c: 2\n");
    CHECK(error.line == 4);
    CHECK(error.message == "b: duplicate key 'c'");

    error = failure("a:\n  - \"x\\0y\"\n  - \xff\n");
    CHECK(error.line == 2);
    CHECK(error.message == "a[0]: contains a NUL byte");

    error = failure("a: [1\n");
    CHECK(error.line >= 1);
    CHECK(error.message.starts_with("invalid YAML: "));

    error = failure("a: 1\n---\nb: 2\n");
    CHECK(error.line == 3);
    CHECK(error.message == "expected a single YAML document");
}

TEST_CASE("yaml doc: size limit and files", "[yaml_doc]") {
    const std::string large(static_cast<std::size_t>(KBL_MAX_YAML_SOURCE) + 1, ' ');
    const config_diagnostic error = failure(large);
    CHECK(error.line == 0);
    CHECK_FALSE(error.message.empty());

    const test_scratch_dir scratch;
    const std::string path = paths_join(scratch.path, "doc.yaml");
    config_diagnostic missing;
    CHECK(yaml_doc_load(path, &missing) == nullptr);
    CHECK(missing.line == 0);
    CHECK(missing.message == "not found");

    test_write_file(path, "a: b\n");
    config_diagnostic unused;
    const doc_ptr doc{yaml_doc_load(path, &unused)};
    REQUIRE(doc != nullptr);
    CHECK(dump(doc.get(), 0) == "{a: 'b'@1}@1");

    kbl_yaml_node node{};
    CHECK_FALSE(yaml_doc_node(doc.get(), 2, &node));
}
