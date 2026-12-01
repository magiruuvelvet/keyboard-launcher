/* plugin library for the loader tests, built once per variant. KBL_TEST_ABI_OFFSET shifts the
 * exported ABI version; KBL_TEST_NO_ENTRY leaves the entry symbol out */

#include "core/plugin_abi.h"

#include <stddef.h>

#ifndef KBL_TEST_ABI_OFFSET
#define KBL_TEST_ABI_OFFSET 0
#endif

static bool fixture_create(const kbl_host *host, kbl_instance *instance, void **state) {
    (void)host;
    (void)instance;
    *state = NULL;
    return true;
}

static void fixture_destroy(void *state) {
    (void)state;
}

static void fixture_query(void *state, uint64_t generation, const kbl_match *match) {
    (void)state;
    (void)generation;
    (void)match;
}

static uint32_t fixture_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    (void)state;
    (void)action_id;
    (void)item_key;
    return KBL_INVOKE_HIDE;
}

static const kbl_plugin fixture_plugin = {
    KBL_ABI_VERSION + KBL_TEST_ABI_OFFSET,
    {"fixture", 7},
    {"Fixture", 7},
    {"Loader test library", 19},
    fixture_create,
    fixture_destroy,
    fixture_query,
    fixture_invoke,
    NULL,
};

#ifdef KBL_TEST_NO_ENTRY
const kbl_plugin *kbl_test_fixture_entry(void);

const kbl_plugin *kbl_test_fixture_entry(void) {
    return &fixture_plugin;
}
#else
const kbl_plugin *kbl_plugin_entry(void) {
    return &fixture_plugin;
}
#endif
