/* keyboard launcher plugin ABI, plain C99.
 *
 * memory is never freed by the side that did not allocate it. data passed host to plugin is
 * valid for the duration of the call unless stated otherwise. data passed plugin to host is
 * copied before the call returns. any change to this file increments KBL_ABI_VERSION. */

#ifndef KBD_LAUNCHER_PLUGIN_ABI_H
#define KBD_LAUNCHER_PLUGIN_ABI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define KBD_LAUNCHER_C_ABI extern "C"
#else
#define KBD_LAUNCHER_C_ABI
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
    KBL_ABI_VERSION = 1,
};

/* exceeding one drops the item, or discards and logs any other call */
enum {
    KBL_MAX_STR_LEN = 65536,
    KBL_MAX_ACTIONS = 32,
    KBL_MAX_ARGS = 4096,
    KBL_MAX_DIAGNOSTICS = 4, /* per instance and generation */
    KBL_MAX_TEXT_IMAGE_LEN = 64,
    KBL_MAX_MESSAGE_ARGS = 32,
};

enum {
    KBL_LAYOUT_LIST = 0,
    KBL_LAYOUT_GRID = 1,
};

/* kinds start at 1, which makes a zero-initialized action invalid */
enum {
    KBL_ACTION_SPAWN = 1,
    KBL_ACTION_OPEN = 2,
    KBL_ACTION_COPY = 3,
    KBL_ACTION_SET_QUERY = 4,
    KBL_ACTION_INVOKE = 5,
    KBL_ACTION_PROMPT = 6,
};

/* kbl_plugin.invoke and kbl_plugin.submit return value. keep shown re-runs the current query as a
 * new generation, keep results keeps the current generation, its selection and its view as they
 * are, and shows the diagnostics reported during invoke. any other value hides */
enum {
    KBL_INVOKE_HIDE = 0,
    KBL_INVOKE_KEEP_SHOWN = 1,
    KBL_INVOKE_KEEP_RESULTS = 2,
};

/* image kinds start at 1, which makes a zero-initialized kind invalid for a non-empty image. file
 * is an absolute path, icon a freedesktop icon theme name, text a short text the host draws as a
 * glyph in the image slot */
enum {
    KBL_IMAGE_FILE = 1,
    KBL_IMAGE_ICON = 2,
    KBL_IMAGE_TEXT = 3,
};

/* kbl_action.flags */
enum {
    KBL_ACTION_SENSITIVE = 1, /* copy only */
};

/* kbl_item.flags */
enum {
    KBL_ITEM_HIGHLIGHT = 1, /* shown only where the instance's configuration allows it */
};

enum {
    KBL_MAX_YAML_SOURCE = 16777216, /* bytes, a larger source is a parse error */
    KBL_YAML_ERROR_SIZE = 512,
};

/* kbl_yaml_node.kind */
enum {
    KBL_YAML_NULL = 0,
    KBL_YAML_SCALAR = 1,
    KBL_YAML_SEQUENCE = 2,
    KBL_YAML_MAPPING = 3,
};

/* opaque instance token, valid until destroy returns */
typedef struct kbl_instance kbl_instance;

/* opaque read-only tree, readable from any thread until freed */
typedef struct kbl_yaml_doc kbl_yaml_doc;

/* UTF-8. an empty string means the field is absent. strings from the host always have a
 * non-null ptr and ptr[len] == '\0'. strings to the host are read by len only and need no
 * terminator */
typedef struct kbl_str {
    const char *ptr;
    size_t len;
} kbl_str;

/* captures[0] is the full query. regex triggers use PCRE2 syntax. capture_set runs parallel to
 * captures: false for a regex group that took no part in the match, whose capture is empty.
 * captures[0] and the prefix remainder are always set */
typedef struct kbl_match {
    kbl_str query;
    uint32_t trigger_index;
    const kbl_str *captures;
    const bool *capture_set;
    uint32_t capture_count;
} kbl_match;

/* the number of filter terms by the tier of their best occurrence across all fields, the rest
 * having only substring occurrences */
typedef struct kbl_filter_rank {
    uint32_t whole_words;
    uint32_t word_prefixes;
} kbl_filter_rank;

/* args is the argv for spawn, the action id and the prompt text for prompt, and exactly one
 * element for every other kind: the path or URL, the text, or the action id. cwd applies to spawn
 * only. prompt takes one line of masked input outside the query and hands it to submit, which a
 * plugin offering it must have */
typedef struct kbl_action {
    kbl_str label;
    uint32_t kind;
    uint32_t flags;
    const kbl_str *args;
    uint32_t arg_count;
    kbl_str cwd;
} kbl_action;

/* image_kind is one of KBL_IMAGE_* and ignored when image is empty. unknown flag bits are ignored.
 * actions[0] is the default action */
typedef struct kbl_item {
    kbl_str key;
    kbl_str title;
    kbl_str subtitle;
    kbl_str image;
    uint32_t image_kind;
    uint32_t flags;
    kbl_str completion;
    const kbl_action *actions;
    uint32_t action_count;
} kbl_item;

/* name is ASCII lowercase letters, digits and '_', starting with a letter */
typedef struct kbl_arg {
    kbl_str name;
    kbl_str value;
} kbl_arg;

/* a source text with optional context. plural is empty for a message with a single form, which
 * leaves count unused. otherwise the singular serves a count of 1, the plural every other count,
 * and {count} stands for the count in decimal. {name} placeholders take the argument of that name,
 * {{ and }} stand for literal braces */
typedef struct kbl_message {
    kbl_str context;
    kbl_str singular;
    kbl_str plural;
    uint64_t count;
    const kbl_arg *args;
    uint32_t arg_count;
} kbl_message;

/* line is 1-based, 0 where none applies. message is NUL-terminated and cut to fit */
typedef struct kbl_yaml_error {
    uint32_t line;
    char message[KBL_YAML_ERROR_SIZE];
} kbl_yaml_error;

/* node 0 is the root. the children of a node are the ids first_child to first_child + count - 1
 * in document order. key is the entry's key when the parent is a mapping, scalar the text of a
 * scalar, both empty otherwise. a quoted "" is an empty scalar, not null. line is 1-based: a
 * mapping entry's is its key's, a value without any text takes its parent's, 0 where none applies */
typedef struct kbl_yaml_node {
    uint32_t kind;
    uint32_t line;
    kbl_str key;
    kbl_str scalar;
    uint32_t first_child;
    uint32_t count;
} kbl_yaml_node;

/* host services. every entry is callable from any thread unless stated otherwise. calls for a
 * superseded generation are accepted and discarded */
typedef struct kbl_host {
    /* index 0 is a scalar value or the first list element. false past the end or for an unknown
     * key. the string stays valid until destroy returns */
    bool (*setting)(kbl_instance *instance, kbl_str key, uint32_t index, kbl_str *out);

    /* the number of values of a settings key, 1 for a string and 0 for an empty list. false for
     * an unknown key or a null value, which tells an empty list apart from an absent key */
    bool (*setting_count)(kbl_instance *instance, kbl_str key, uint32_t *count);
    uint32_t (*item_cap)(kbl_instance *instance);

    /* both stay valid until destroy returns */
    kbl_str (*private_dir)(kbl_instance *instance);
    kbl_str (*config_dir)(kbl_instance *instance);

    /* the instance's preferred language tags in order, index 0 the most preferred, such as "de"
     * or "pt-BR". false past the end, an empty list leaves only the plugin's source data. the
     * string stays valid until destroy returns */
    bool (*language)(kbl_instance *instance, uint32_t index, kbl_str *out);
    void (*log)(kbl_instance *instance, kbl_str message);
    bool (*is_canceled)(kbl_instance *instance, uint64_t generation);

    /* true when the time is up, false as soon as the generation is canceled */
    bool (*wait)(kbl_instance *instance, uint64_t generation, uint32_t milliseconds);
    void (*set_layout)(kbl_instance *instance, uint64_t generation, uint32_t layout);

    /* discarded once query has returned for the generation */
    void (*push_items)(kbl_instance *instance, uint64_t generation, const kbl_item *items, uint32_t count);

    /* an image that would make the item invalid is discarded and logged */
    void (*set_image)(kbl_instance *instance, uint64_t generation, kbl_str key, uint32_t image_kind, kbl_str image);

    /* a non-selectable row at the top of the generation's section. an empty or invalid UTF-8
     * message, or one beyond KBL_MAX_DIAGNOSTICS, is discarded. during invoke or submit, those for
     * the generation of the latest query are held until the call returns, and are shown only when
     * it returns KBL_INVOKE_KEEP_RESULTS without a set_query follow-up */
    void (*diagnostic)(kbl_instance *instance, uint64_t generation, kbl_str message);

    /* worker thread during invoke or submit only. copies the action, a later call replaces it.
     * invoke and prompt actions are rejected. the disposition replaces the hide of a spawn, open
     * or copy, and is ignored after a set_query */
    void (*follow_up)(kbl_instance *instance, const kbl_action *action);

    /* translates message for the instance's plugin and replaces its placeholders. writes the
     * UTF-8 result and a NUL into out only when capacity holds both, and returns the result's
     * length without the NUL either way. invalid UTF-8, an invalid argument name, an empty
     * singular or an exceeded limit yields an empty result and 0, and is logged */
    size_t (*translate)(kbl_instance *instance, const kbl_message *message, char *out, size_t capacity);

    /* replaces a "~" that is the whole path or followed by '/' with the home directory and leaves
     * every other path unchanged, "~user" and relative paths included. writes into out under the
     * contract of translate. invalid UTF-8 or a result above KBL_MAX_STR_LEN yields an empty
     * result and 0, and is logged */
    size_t (*expand_path)(kbl_instance *instance, kbl_str path, char *out, size_t capacity);

    /* true when every term of filter, split on characters with the Unicode White_Space property,
     * occurs in one of the fields. terms and fields compare after Unicode simple case folding,
     * independent of locale and without normalization. bytes outside valid UTF-8 stay unfolded
     * and compare exactly. an empty filter matches. strings are read by length, a null pointer
     * counts as empty and null fields as none */
    bool (*filter_match)(kbl_str filter, const kbl_str *fields, uint32_t count);

    /* true exactly when filter_match is, and then fills out unless it is null. an occurrence
     * starts a word after a field edge, a White_Space character, a character of Unicode general
     * category P or an ASCII punctuation character, judged on the folded text, and is a whole word
     * when one also follows it. all other characters and bytes outside valid UTF-8 belong to words */
    bool (*filter_rank)(kbl_str filter, const kbl_str *fields, uint32_t count, kbl_filter_rank *out);

    /* both return null on failure and fill error unless it is null. duplicate keys, invalid
     * UTF-8 and NUL bytes are errors, anchors, aliases and merge keys are resolved. the plugin
     * frees the document with yaml_free, the host frees any it still holds after destroy */
    kbl_yaml_doc *(*yaml_parse)(kbl_instance *instance, kbl_str source, kbl_yaml_error *error);

    /* path is absolute or relative to config_dir */
    kbl_yaml_doc *(*yaml_load)(kbl_instance *instance, kbl_str path, kbl_yaml_error *error);

    /* false for an id outside the document. the strings stay valid until the document is freed */
    bool (*yaml_node)(const kbl_yaml_doc *doc, uint32_t id, kbl_yaml_node *out);

    /* null is ignored */
    void (*yaml_free)(kbl_instance *instance, kbl_yaml_doc *doc);
} kbl_host;

/* all calls run serially on the instance's worker thread. host and instance stay valid until
 * destroy returns. a false return from create disables the instance without a destroy call. the
 * plugin releases its partial state and logs why before returning. destroy stops and joins every
 * thread the plugin started. visible may be null, and submit when the plugin offers no prompt
 * action. submit gets the entered text, empty or not, valid until it returns. the plugin keeps no
 * reference to it and wipes any copy once it no longer needs it */
typedef struct kbl_plugin {
    /* stays the first field in every ABI version, which lets the host check it before anything else */
    uint32_t abi_version;
    kbl_str id;
    kbl_str name;
    kbl_str description;
    bool (*create)(const kbl_host *host, kbl_instance *instance, void **state);
    void (*destroy)(void *state);
    void (*query)(void *state, uint64_t generation, const kbl_match *match);
    uint32_t (*invoke)(void *state, kbl_str action_id, kbl_str item_key);
    void (*visible)(void *state, uint64_t generation, const kbl_str *keys, uint32_t count);
    uint32_t (*submit)(void *state, kbl_str action_id, kbl_str item_key, kbl_str input);
} kbl_plugin;

typedef const kbl_plugin *(*kbl_plugin_entry_fn)(void);

#ifdef __cplusplus
}
#endif

/* exported by every plugin library, returns a static descriptor */
#define KBL_PLUGIN_ENTRY_SYMBOL "kbl_plugin_entry"
KBD_LAUNCHER_C_ABI const kbl_plugin *kbl_plugin_entry(void);

#endif
