/* a plugin written in C, checking that the ABI header compiles as C and that both languages agree
 * on the layout */

#include "plugin_abi.h"

#include <string.h>

const kbl_plugin *test_c_plugin_entry(void);

typedef struct c_plugin_state {
    const kbl_host *host;
    kbl_instance *instance;
} c_plugin_state;

static c_plugin_state c_state;

static kbl_str c_str(const char *text) {
    kbl_str str = {text, strlen(text)};
    return str;
}

static bool c_create(const kbl_host *host, kbl_instance *instance, void **state) {
    c_state.host = host;
    c_state.instance = instance;
    *state = &c_state;
    return true;
}

static void c_destroy(void *state) {
    (void)state;
}

static void c_query(void *state, uint64_t generation, const kbl_match *match) {
    const c_plugin_state *self = (const c_plugin_state *)state;
    uint32_t last = match->capture_count - 1;
    while (last > 0 && !match->capture_set[last]) {
        --last;
    }
    const kbl_str argv[2] = {c_str("mpv"), match->captures[last]};
    const kbl_action action = {c_str("Play"), KBL_ACTION_SPAWN, 0, argv, 2, c_str("/tmp")};
    const kbl_item item = {c_str("key"), c_str("title"), c_str("subtitle"), c_str("video"), KBL_IMAGE_ICON,
        KBL_ITEM_HIGHLIGHT, c_str("completion"), &action, 1};

    self->host->set_layout(self->instance, generation, KBL_LAYOUT_GRID);
    self->host->push_items(self->instance, generation, &item, 1);
    self->host->diagnostic(self->instance, generation, c_str("backend down"));
}

static uint32_t c_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    const c_plugin_state *self = (const c_plugin_state *)state;
    const kbl_action action = {item_key, KBL_ACTION_COPY, KBL_ACTION_SENSITIVE, &action_id, 1, {NULL, 0}};

    self->host->follow_up(self->instance, &action);
    return KBL_INVOKE_KEEP_SHOWN;
}

static const kbl_plugin c_plugin = {
    KBL_ABI_VERSION,
    {"c-plugin", 8},
    {"C plugin", 8},
    {"Written in C", 12},
    c_create,
    c_destroy,
    c_query,
    c_invoke,
    NULL,
    NULL,
};

const kbl_plugin *test_c_plugin_entry(void) {
    return &c_plugin;
}
