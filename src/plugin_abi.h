/* Keyboard Launcher plugin ABI, C99.
 *
 * A plugin is a shared library that exports kbl_plugin_entry. The host loads the library and creates
 * one or more instances of the plugin from the user's configuration. Each instance has its own
 * settings, triggers, state and section in the result window.
 *
 *
 * VERSIONING
 *
 * The host loads a plugin only if its abi_version is equal to the KBL_ABI_VERSION of the host.
 * From the v1 release on, every ABI change increments KBL_ABI_VERSION. Before v1, the ABI can change
 * incompatibly while the version stays 1. Until then, rebuild plugins for every host version.
 *
 *
 * MEMORY
 *
 * Only the side that allocates memory frees it.
 * Data from the host is valid until the call returns, unless this file specifies a longer lifetime.
 * The host copies data from the plugin before the call returns.
 * The host trusts pointers from the plugin. A length or count larger than the actual buffer causes
 * an out-of-bounds read.
 *
 *
 * THREADS
 *
 * Each instance has one worker thread. The host calls all kbl_plugin functions of an instance on that
 * thread, one at a time. State that only these functions access does not require locks.
 * Different instances of a plugin run concurrently. Data that instances share, such as global
 * variables, requires synchronization.
 * The plugin can start its own threads. It must stop and join them before destroy returns.
 * The plugin can call host services from any thread, except follow_up.
 *
 *
 * GENERATIONS
 *
 * A generation is a non-zero number that identifies one run of a query. Numbers increase over time.
 * An instance has at most one current generation. It becomes current when the host queues the query
 * call. The host cancels it when one of these events occurs:
 *   1. A newer query selects the instance.
 *   2. A newer query does not select the instance.
 *   3. The user activates an invoke action or submits a prompt of the instance.
 *   4. The host destroys the instance.
 * In case 3, KBL_INVOKE_KEEP_RESULTS can make the generation current again.
 *
 * The host ignores updates for a generation that is not current. The plugin does not have to check
 * is_canceled before an update. Long operations should check it, or use wait, to stop early.
 *
 *
 * LIFECYCLE
 *
 * create is the first call. If it returns false, the host does not call the instance again.
 * query, visible, invoke and submit follow in any number.
 * destroy is the last call. The host discards queued query and visible calls before destroy. Queued
 * invoke and submit calls still run.
 *
 *
 * INVALID DATA
 *
 * push_items drops and logs each invalid item. The other items of the batch remain valid.
 * Other services discard and log an invalid call, unless their description specifies otherwise.
 * The host ignores unknown flag bits. */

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

/* Limits for data from the plugin. Lengths are in bytes. */
enum {
    KBL_MAX_STR_LEN = 65536,     /* every kbl_str, except the source of yaml_parse and filter strings */
    KBL_MAX_ACTIONS = 32,        /* per item */
    KBL_MAX_ARGS = 4096,         /* per action */
    KBL_MAX_DIAGNOSTICS = 4,     /* per instance and generation */
    KBL_MAX_TEXT_IMAGE_LEN = 64, /* image string of kind KBL_IMAGE_TEXT */
    KBL_MAX_MESSAGE_ARGS = 32,   /* per kbl_message */
};

/* Section layouts for set_layout. The default is KBL_LAYOUT_LIST. */
enum {
    KBL_LAYOUT_LIST = 0, /* one row per item with image, title and subtitle */
    KBL_LAYOUT_GRID = 1, /* cells with a large image and the title below it */
};

/* Values of kbl_action.kind. 0 is invalid. The text below omits the prefix KBL_ACTION_.
 *
 * SPAWN      Start a detached process without a shell. args is the argv. args[0] must not be empty.
 *            A program without '/' is searched in PATH.
 * OPEN       Open a path or URL with the default handler of the desktop. args[0] is the path or URL.
 * COPY       Copy text to the clipboard. args[0] is the text.
 * SET_QUERY  Replace the query. args[0] is the new query.
 * INVOKE     Call kbl_plugin.invoke. args[0] is the action id.
 * PROMPT     Read one line of masked input, then call kbl_plugin.submit. args[0] is the action id,
 *            args[1] is the prompt text. The input does not become part of the query. The plugin must
 *            implement submit.
 *
 * SPAWN accepts 1 to KBL_MAX_ARGS args. PROMPT requires exactly 2 non-empty args. All other kinds
 * require exactly 1 non-empty arg.
 *
 * The window hides after SPAWN, OPEN and COPY. It stays visible after SET_QUERY. After INVOKE and
 * PROMPT, the return value of invoke or submit controls the window. */
enum {
    KBL_ACTION_SPAWN = 1,
    KBL_ACTION_OPEN = 2,
    KBL_ACTION_COPY = 3,
    KBL_ACTION_SET_QUERY = 4,
    KBL_ACTION_INVOKE = 5,
    KBL_ACTION_PROMPT = 6,
};

/* Return values of kbl_plugin.invoke and kbl_plugin.submit. Any other value has the effect of
 * KBL_INVOKE_HIDE. The list omits the prefix KBL_INVOKE_.
 *
 * HIDE          Hide the window and clear the query.
 * KEEP_SHOWN    Run the current query again as a new generation.
 * KEEP_RESULTS  Make the previous generation current again, unless a newer query started. Items,
 *               selection and scroll position do not change. The host shows the diagnostics from
 *               the invoke or submit call. It does not apply images that the plugin sent while the
 *               generation was not current. It repeats the last visible call, so that the plugin can
 *               send them again. The host still ignores push_items for the generation. */
enum {
    KBL_INVOKE_HIDE = 0,
    KBL_INVOKE_KEEP_SHOWN = 1,
    KBL_INVOKE_KEEP_RESULTS = 2,
};

/* Image kinds. 0 is invalid for a non-empty image string. */
enum {
    KBL_IMAGE_FILE = 1, /* absolute path of an image file */
    KBL_IMAGE_ICON = 2, /* freedesktop icon theme name */
    KBL_IMAGE_TEXT = 3, /* short text, typically one character, that the host draws as the image */
};

/* Bits of kbl_action.flags. */
enum {
    /* Only for KBL_ACTION_COPY. The host requests that clipboard managers do not record the text, and
     * clears the clipboard after a configurable delay if the text is still there. */
    KBL_ACTION_SENSITIVE = 1,
};

/* Bits of kbl_item.flags. */
enum {
    /* Mark the item visually. This has an effect only if the user enables highlights for the instance.
     * The plugin can not query this option. */
    KBL_ITEM_HIGHLIGHT = 1,
};

enum {
    KBL_MAX_YAML_SOURCE = 16777216, /* maximum size of a YAML source in bytes */
    KBL_YAML_ERROR_SIZE = 512,      /* size of kbl_yaml_error.message in bytes, including the NUL */
};

/* Values of kbl_yaml_node.kind. */
enum {
    KBL_YAML_NULL = 0,
    KBL_YAML_SCALAR = 1,
    KBL_YAML_SEQUENCE = 2,
    KBL_YAML_MAPPING = 3,
};

/* Opaque instance token. Valid until destroy returns. */
typedef struct kbl_instance kbl_instance;

/* Opaque, read-only YAML document. Any thread can read it until yaml_free. */
typedef struct kbl_yaml_doc kbl_yaml_doc;

/* UTF-8 string. len is the length in bytes without a terminator.
 *
 * In a string from the host, ptr is never null and ptr[len] is '\0'.
 * In a string from the plugin, a terminator is not necessary. ptr can be null if len is 0.
 *
 * An empty string in an optional field means that the field is absent. */
typedef struct kbl_str {
    const char *ptr;
    size_t len;
} kbl_str;

/* The query and the trigger that selected the instance.
 *
 * The contents of captures depend on the trigger type in the configuration:
 *   any     captures[0] is the full query.
 *   prefix  captures[0] is the full query, captures[1] is the text after the prefix.
 *   regex   captures[0] is the full query, captures[1] and up are the groups of the pattern. The
 *           pattern uses PCRE2 syntax and always matches the full query. */
typedef struct kbl_match {
    kbl_str query;
    uint32_t trigger_index; /* 0-based position in the trigger list of the instance */
    const kbl_str *captures;

    /* Parallel to captures. False only for a regex group that did not participate in the match. Its
     * capture is empty. A group that matched the empty string is true. */
    const bool *capture_set;
    uint32_t capture_count; /* number of elements in captures and in capture_set */
} kbl_match;

/* Match quality from filter_rank. Each filter term counts at most once, by its best occurrence in all
 * fields. The order from best to worst is whole word, word prefix, other substring. Terms that occur
 * only as other substrings are not part of either count. */
typedef struct kbl_filter_rank {
    uint32_t whole_words;
    uint32_t word_prefixes;
} kbl_filter_rank;

/* One operation of an item. */
typedef struct kbl_action {
    kbl_str label;       /* required, display text */
    uint32_t kind;       /* KBL_ACTION_SPAWN to KBL_ACTION_PROMPT */
    uint32_t flags;      /* KBL_ACTION_SENSITIVE or 0 */
    const kbl_str *args; /* depends on kind, see the KBL_ACTION_* kinds */
    uint32_t arg_count;
    kbl_str cwd; /* optional, only for KBL_ACTION_SPAWN, absolute path, default is the home directory */
} kbl_action;

/* One selectable result. */
typedef struct kbl_item {
    kbl_str key;               /* required, unique within the instance and generation */
    kbl_str title;             /* required */
    kbl_str subtitle;          /* optional */
    kbl_str image;             /* optional, the host shows a generic image if empty */
    uint32_t image_kind;       /* KBL_IMAGE_*, ignored if image is empty */
    uint32_t flags;            /* KBL_ITEM_HIGHLIGHT or 0 */
    kbl_str completion;        /* optional, query text for the Tab key */
    const kbl_action *actions; /* actions[0] is the default action */
    uint32_t action_count;     /* the user can not activate an item with 0 actions */
} kbl_item;

/* Value for a placeholder in a kbl_message. */
typedef struct kbl_arg {
    kbl_str name; /* ASCII lowercase letters, digits and '_', starts with a letter */
    kbl_str value;
} kbl_arg;

/* Text for translate.
 *
 * singular is the source text and also the lookup key together with context. If plural is empty, the
 * host always uses singular and ignores count. Otherwise the source text is singular for a count of 1
 * and plural for every other count.
 *
 * The host replaces {name} with the value of the argument with that name. If plural is not empty, the
 * host replaces {count} with count in decimal and ignores an argument with the name "count". {{ and }}
 * produce literal braces. The host does not search values for placeholders. An unused argument is
 * valid. A placeholder without an argument stays in the text, and the host logs it. */
typedef struct kbl_message {
    kbl_str context;  /* optional, separates equal source texts with different meanings */
    kbl_str singular; /* required */
    kbl_str plural;   /* optional */
    uint64_t count;
    const kbl_arg *args;
    uint32_t arg_count;
} kbl_message;

/* Error from yaml_parse or yaml_load. */
typedef struct kbl_yaml_error {
    uint32_t line;                     /* 1-based, 0 if a line does not apply */
    char message[KBL_YAML_ERROR_SIZE]; /* NUL-terminated UTF-8, the host truncates long messages */
} kbl_yaml_error;

/* One node of a YAML document. Node 0 is the root. The children of a node have consecutive ids from
 * first_child to first_child + count - 1, in document order. */
typedef struct kbl_yaml_node {
    uint32_t kind; /* KBL_YAML_* */

    /* 1-based source line, 0 if a line does not apply. The line of a mapping entry is the line of its
     * key. A value without source text has the line of its parent. */
    uint32_t line;
    kbl_str key;          /* key of a mapping entry, otherwise empty */
    kbl_str scalar;       /* text of a scalar, otherwise empty. A quoted "" is an empty scalar, not a null */
    uint32_t first_child; /* valid only if count is not 0 */
    uint32_t count;       /* number of children, 0 for a scalar or null */
} kbl_yaml_node;

/* Host services. The table is valid until destroy returns. */
typedef struct kbl_host {
    /* Instance configuration. These values do not change during the lifetime of the instance. The
     * strings are valid until destroy returns. */

    /* Read one value of a settings key. A string setting has one value at index 0. A list setting has
     * one value per element. Returns false if the key is absent or null, or if index is out of range.
     * An empty string is a valid value. */
    bool (*setting)(kbl_instance *instance, kbl_str key, uint32_t index, kbl_str *out);

    /* Read the number of values of a settings key. The count is 1 for a string and 0 for an empty
     * list. Returns false if the key is absent or null. */
    bool (*setting_count)(kbl_instance *instance, kbl_str key, uint32_t *count);

    /* Maximum number of items per generation. The host ignores items beyond it. */
    uint32_t (*item_cap)(kbl_instance *instance);

    /* Absolute path of a writable directory that only this instance uses. It exists when the host calls
     * create. The configuration selects one of two types. The host deletes a temporary directory after
     * destroy. A persistent directory remains, but the user can delete it at any time. Use it only
     * for data that the plugin can generate again. */
    kbl_str (*private_dir)(kbl_instance *instance);

    /* Absolute path of the directory that contains the configuration file. */
    kbl_str (*config_dir)(kbl_instance *instance);

    /* Read one language tag from the list of preferred languages, for example "de" or "pt-BR". Index 0
     * is the most preferred language. Returns false if index is out of range. The list can be empty. In
     * that case, use the default texts of the plugin. */
    bool (*language)(kbl_instance *instance, uint32_t index, kbl_str *out);

    /* Logging and cancellation. */

    /* Write one line to the log of the host. The host adds the instance name. */
    void (*log)(kbl_instance *instance, kbl_str message);

    /* Returns true if generation is not the current generation. */
    bool (*is_canceled)(kbl_instance *instance, uint64_t generation);

    /* Block for the specified time. Returns true after the full time. Returns false as soon as the host
     * cancels the generation, or immediately if it is not current. During invoke and submit, the
     * generation of the latest query is not current. */
    bool (*wait)(kbl_instance *instance, uint64_t generation, uint32_t milliseconds);

    /* Results. The host ignores these calls if generation is not current. All of them except push_items
     * stay available after query returns. */

    /* Set the layout of the section. layout is one of KBL_LAYOUT_*. */
    void (*set_layout)(kbl_instance *instance, uint64_t generation, uint32_t layout);

    /* Append items to the section. The plugin can call this more than once per generation. The host
     * ignores calls after query returns for the generation, and items beyond item_cap.
     * An item is invalid if a required field is empty, if its key already exists in the generation, or
     * if a field, image or action violates the rules in this file. */
    void (*push_items)(kbl_instance *instance, uint64_t generation, const kbl_item *items, uint32_t count);

    /* Replace the image of the item with this key. An empty image selects the generic image. The host
     * ignores a key that is not in the section. */
    void (*set_image)(kbl_instance *instance, uint64_t generation, kbl_str key, uint32_t image_kind, kbl_str image);

    /* Show a message to the user at the top of the section, for example an error. The user can not
     * select it. It does not count toward item_cap. The host ignores an empty message. It discards and
     * logs messages beyond KBL_MAX_DIAGNOSTICS.
     * During invoke and submit, use the generation of the latest query. The host then shows the message
     * only if the call returns KBL_INVOKE_KEEP_RESULTS without a KBL_ACTION_SET_QUERY follow-up. */
    void (*diagnostic)(kbl_instance *instance, uint64_t generation, kbl_str message);

    /* Set an action that the host runs after invoke or submit returns. Call this only on the worker
     * thread during invoke or submit. A later valid call replaces the action.
     * The action follows the same rules as an item action, including the required label.
     * KBL_ACTION_INVOKE and KBL_ACTION_PROMPT are invalid here.
     * After KBL_ACTION_SPAWN, KBL_ACTION_OPEN and KBL_ACTION_COPY, the return value of invoke or submit
     * controls the window. After KBL_ACTION_SET_QUERY, the host ignores the return value. */
    void (*follow_up)(kbl_instance *instance, const kbl_action *action);

    /* Text output. translate and expand_path write UTF-8 text to a buffer of the plugin.
     * Both return the length of the result in bytes without the NUL. They write the result and a NUL
     * only if capacity is larger than that length. Otherwise they do not change the buffer, and the
     * plugin can call again with a larger one. out can be null to query the length.
     * On an error, both log it, produce an empty result and return 0. */

    /* Translate a message to the preferred language and replace its placeholders. If a translation does
     * not exist, the result uses the source text.
     * Errors are an empty singular, an invalid argument name, invalid UTF-8 and a value above a limit. */
    size_t (*translate)(kbl_instance *instance, const kbl_message *message, char *out, size_t capacity);

    /* Replace a leading "~" with the home directory if it is the whole path or if '/' follows it. Other
     * paths do not change, including "~user" and relative paths.
     * Errors are invalid UTF-8 and a path or result longer than KBL_MAX_STR_LEN. */
    size_t (*expand_path)(kbl_instance *instance, kbl_str path, char *out, size_t capacity);

    /* Filter. Whitespace separates the terms of a filter. The filter matches if every term is a
     * substring of at least one field. A filter without terms matches everything, also without fields.
     *
     * Whitespace is every character with the Unicode property White_Space. The comparison ignores case
     * through Unicode simple case folding. It does not depend on the locale and does not normalize the
     * text. Bytes that are not valid UTF-8 match only equal bytes.
     *
     * A string with a null ptr is empty. If fields is null, the host ignores count. */

    /* Returns true if the filter matches. */
    bool (*filter_match)(kbl_str filter, const kbl_str *fields, uint32_t count);

    /* Returns the same value as filter_match. If the filter matches and out is not null, the host writes
     * the match quality to out. Otherwise out does not change.
     *
     * A word boundary is the start or end of a field, whitespace, a character of the Unicode general
     * category P, or an ASCII punctuation character. A whole word has a boundary on both sides. A word
     * prefix has a boundary only before it. */
    bool (*filter_rank)(kbl_str filter, const kbl_str *fields, uint32_t count, kbl_filter_rank *out);

    /* YAML. The host resolves anchors, aliases and merge keys. Duplicate keys in a mapping, more than
     * one document in a source, invalid UTF-8 and NUL bytes are errors. An empty source produces a
     * document with a null root.
     *
     * yaml_parse and yaml_load return null on failure and write the first error to error if it is not
     * null. The host does not log these errors. Free each document with yaml_free. After destroy
     * returns, the host frees all remaining documents of the instance. */

    /* Parse a YAML text of at most KBL_MAX_YAML_SOURCE bytes. */
    kbl_yaml_doc *(*yaml_parse)(kbl_instance *instance, kbl_str source, kbl_yaml_error *error);

    /* Parse a YAML file of at most KBL_MAX_YAML_SOURCE bytes. A relative path starts at config_dir. The
     * host does not expand "~". */
    kbl_yaml_doc *(*yaml_load)(kbl_instance *instance, kbl_str path, kbl_yaml_error *error);

    /* Read one node. Returns false if id is out of range. The strings are valid until yaml_free. */
    bool (*yaml_node)(const kbl_yaml_doc *doc, uint32_t id, kbl_yaml_node *out);

    /* Free a document of this instance. The host ignores null. */
    void (*yaml_free)(kbl_instance *instance, kbl_yaml_doc *doc);
} kbl_host;

/* Plugin descriptor. It must stay valid and constant while the library is loaded.
 * create, destroy, query and invoke are required. visible and submit can be null. */
typedef struct kbl_plugin {
    /* Must be KBL_ABI_VERSION. This is the first field in every ABI version. The host reads it before
     * all other fields. */
    uint32_t abi_version;
    kbl_str id;          /* identifies the plugin, for example in the lookup of translations */
    kbl_str name;        /* display name in the source language */
    kbl_str description; /* one line in the source language */

    /* Create the state of an instance. The host passes *state to all other functions. host and instance
     * are valid until destroy returns.
     * On failure, free all resources, log the reason and return false. The host then disables the
     * instance and does not call destroy. */
    bool (*create)(const kbl_host *host, kbl_instance *instance, void **state);

    /* Stop and join all threads of the instance and free its state. The host waits for this function
     * during reload and exit. */
    void (*destroy)(void *state);

    /* Produce the results for a query with push_items. Return early if the host cancels the generation.
     * Other calls to the instance wait until query returns. Do slow work that is not necessary for the
     * items, such as thumbnails, on a separate thread and send the result with set_image. */
    void (*query)(void *state, uint64_t generation, const kbl_match *match);

    /* Run a KBL_ACTION_INVOKE action. action_id is args[0] of the action, item_key is the key of its
     * item. Returns one of KBL_INVOKE_*.
     * To start a process or access the clipboard, use follow_up. */
    uint32_t (*invoke)(void *state, kbl_str action_id, kbl_str item_key);

    /* Optional. The host calls this when the set of visible items changes. keys is the complete set in
     * display order and includes some items near the visible area. count can be 0.
     * Use it only to prioritize work, such as loading images. The host can skip intermediate sets. */
    void (*visible)(void *state, uint64_t generation, const kbl_str *keys, uint32_t count);

    /* Required for KBL_ACTION_PROMPT, otherwise optional. Process the input of a prompt. action_id,
     * item_key and the return value are the same as for invoke. input can be empty.
     * input can contain a secret. Do not store a pointer to it. Overwrite each copy as soon as it is no
     * longer necessary. */
    uint32_t (*submit)(void *state, kbl_str action_id, kbl_str item_key, kbl_str input);
} kbl_plugin;

/* Type of kbl_plugin_entry. */
typedef const kbl_plugin *(*kbl_plugin_entry_fn)(void);

#ifdef __cplusplus
}
#endif

#define KBL_PLUGIN_ENTRY_SYMBOL "kbl_plugin_entry"

/* Entry point. Every plugin library must export this function. It returns a pointer to the static
 * plugin descriptor. The host calls it once per instance, before create. Other instances of the plugin
 * can run at the same time. */
KBD_LAUNCHER_C_ABI const kbl_plugin *kbl_plugin_entry(void);

#endif
