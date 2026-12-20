// shows the icon theme image specified by capture 1, titled with that name

#include "plugin_abi.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#define STR_LIT(s) {(s), sizeof(s) - 1}

typedef struct icon_lookup_state {
    const kbl_host *host;
    kbl_instance *instance;
} icon_lookup_state;

static bool icon_lookup_create(const kbl_host *host, kbl_instance *instance, void **state) {
    icon_lookup_state *s = (icon_lookup_state *)malloc(sizeof(*s));
    if (s == NULL) {
        const kbl_str message = STR_LIT("out of memory");
        host->log(instance, message);
        return false;
    }
    s->host = host;
    s->instance = instance;
    *state = s;
    return true;
}

static void icon_lookup_destroy(void *state) {
    free(state);
}

static void icon_lookup_query(void *state, uint64_t generation, const kbl_match *match) {
    const icon_lookup_state *s = (const icon_lookup_state *)state;
    // an empty title would make the host drop the item
    if (match->capture_count < 2 || !match->capture_set[1] || match->captures[1].len == 0) {
        return;
    }

    const kbl_str name = match->captures[1];
    kbl_item item = {0};
    item.key = name;
    item.title = name;
    item.image = name;
    item.image_kind = KBL_IMAGE_ICON;
    s->host->push_items(s->instance, generation, &item, 1);
}

static uint32_t icon_lookup_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    (void)state;
    (void)action_id;
    (void)item_key;
    return KBL_INVOKE_HIDE;
}

static const kbl_plugin ICON_LOOKUP_PLUGIN = {
    .abi_version = KBL_ABI_VERSION,
    .id = STR_LIT("icon-lookup"),
    .name = STR_LIT("Icon lookup"),
    .description = STR_LIT("Show the icon theme image of a name"),
    .create = icon_lookup_create,
    .destroy = icon_lookup_destroy,
    .query = icon_lookup_query,
    .invoke = icon_lookup_invoke,
    .visible = NULL,
    .submit = NULL,
};

const kbl_plugin *kbl_plugin_entry(void) {
    return &ICON_LOOKUP_PLUGIN;
}
