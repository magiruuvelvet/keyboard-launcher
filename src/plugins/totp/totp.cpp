#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/shared/plugin_file.h"
#include "plugins/totp/totp_db.h"
#include "plugins/totp/totp_otp.h"

#include <sodium.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace {

using steady_time = std::chrono::steady_clock::time_point;
using wall_time = std::chrono::system_clock::time_point;

constexpr std::string_view DEFAULT_DATABASE = "totp.kltotp"; // in the config directory
constexpr std::string_view DEFAULT_ICON = "dialog-password";
constexpr u32 DEFAULT_LOCK_AFTER_SECONDS = 300;
constexpr std::string_view TOOL_NAME = "kbd-launcher-totp";

constexpr kbl_str UNLOCK_ID = str_from("unlock");
constexpr kbl_str COPY_ID = str_from("copy");
constexpr kbl_str COPY_NEXT_ID = str_from("copy-next");
constexpr kbl_str LOCK_ID = str_from("lock");
constexpr std::string_view UNLOCK_KEY = "unlock"; // the only item while locked
constexpr u32 ENTRY_ACTIONS = 3;

// the steady clock stands still during suspend on some systems, which would stretch the key's
// lifetime by the time suspended. the deadline thread therefore wakes at least this often to
// check the wall clock as well
constexpr auto DEADLINE_RECHECK = std::chrono::seconds{5};

struct totp_state final {
    const kbl_host *host;
    kbl_instance *instance;
    std::string database;
    std::string database_dir;
    std::string image;
    u32 image_kind = KBL_IMAGE_ICON;
    u32 lock_after_seconds = DEFAULT_LOCK_AFTER_SECONDS;
    bool hide_obsolete = false;
    u64 generation = 0; // of the latest query, which diagnostics during invoke and submit belong to

    // guards everything below. the worker holds it through a query or invoke, the deadline thread
    // only to check and lock
    std::mutex mutex;
    std::condition_variable changed;
    bool stopping = false;
    bool unlocked = false;
    SecureBuffer key;
    totp_db db;
    plugin_file_id file_id;
    steady_time steady_deadline;
    wall_time wall_deadline;

    std::thread deadline_thread;
};

// caller holds the mutex
void lock_now(totp_state *s) {
    s->unlocked = false;
    s->key.release();
    s->db.entries.clear();
    s->db.payload.release();
}

// caller holds the mutex. time passes on either clock, which covers suspend and wall clock jumps
bool expired(const totp_state &s) {
    return std::chrono::steady_clock::now() >= s.steady_deadline || std::chrono::system_clock::now() >= s.wall_deadline;
}

// caller holds the mutex
void lock_if_expired(totp_state *s) {
    if (s->unlocked && expired(*s)) {
        lock_now(s);
    }
}

void deadline_main(totp_state *s) {
    std::unique_lock<std::mutex> lock{s->mutex};
    while (!s->stopping) {
        lock_if_expired(s);
        if (s->unlocked) {
            const auto remaining = s->steady_deadline - std::chrono::steady_clock::now();
            s->changed.wait_for(lock, std::min<std::chrono::steady_clock::duration>(remaining, DEADLINE_RECHECK));
        } else {
            s->changed.wait(lock);
        }
    }
}

void report_status(const totp_state &s, totp_db_status status, std::string_view cause = {}) {
    const kbl_arg args[] = {{str_from("path"), str_from(s.database)}};
    str_report(s.host, s.instance, s.generation, totp_db_status_text(status), args, cause);
}

void report_missing(const totp_state &s) {
    std::string command{TOOL_NAME};
    command += " --database ";
    str_append_shell_word(&command, s.database);
    command += " init";
    const kbl_arg args[] = {{str_from("path"), str_from(s.database)}, {str_from("command"), str_from(command)}};
    str_diagnostic(s.host, s.instance, s.generation, "No database exists at {path}. Create it with {command}", args);
}

// reads the database file and parses its header. false after reporting why not
bool read_database(const totp_state &s, std::vector<u8> *bytes, plugin_file_id *id, totp_header *header) {
    std::string cause;

    switch (plugin_file_read(s.database, bytes, id, &cause)) {
        case plugin_file_status::ok:
            break;
        case plugin_file_status::missing:
            report_missing(s);
            return false;
        case plugin_file_status::failed:
        default:
            report_status(s, totp_db_status::read_failed, cause);
            return false;
    }

    const totp_db_status status = totp_db_parse_header(*bytes, header);
    if (status != totp_db_status::ok) {
        report_status(s, status);
        return false;
    }

    return true;
}

// caller holds the mutex. re-reads a changed file under the held key, locking when the
// passphrase changed or the file can't be read. false after locking and reporting a failure
bool refresh(totp_state *s) {
    plugin_file_id id;
    std::string cause;

    switch (plugin_file_stat(s->database, &id, &cause)) {
        case plugin_file_status::ok:
            if (id == s->file_id) {
                return true;
            }
            break;
        case plugin_file_status::missing:
            lock_now(s);
            report_missing(*s);
            return false;
        case plugin_file_status::failed:
        default:
            lock_now(s);
            report_status(*s, totp_db_status::read_failed, cause);
            return false;
    }

    std::vector<u8> bytes;
    totp_header header;

    if (!read_database(*s, &bytes, &id, &header)) {
        lock_now(s);
        return false;
    }

    if (!totp_db_same_kdf(header, s->db.header)) {
        lock_now(s); // a new passphrase, which the next unlock asks for
        return true;
    }

    totp_db db;
    std::string detail;
    const totp_db_status status = totp_db_decrypt(bytes, header, s->key, &db, &detail);

    if (status != totp_db_status::ok) {
        lock_now(s);
        report_status(*s, status, detail);
        return false;
    }

    s->db = std::move(db);
    s->file_id = id;

    return true;
}

void push_unlock_item(const totp_state &s, u64 generation) {
    const std::string label = str_translate(s.host, s.instance, "Unlock");
    const std::string prompt = str_translate(s.host, s.instance, "Passphrase");
    const kbl_str args[] = {UNLOCK_ID, str_from(prompt)};

    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_PROMPT;
    action.args = args;
    action.arg_count = 2;

    kbl_item item{};
    item.key = str_from(UNLOCK_KEY);
    item.title = str_from(label);
    item.subtitle = str_from(s.database);
    item.image = str_from(s.image);
    item.image_kind = s.image_kind;
    item.actions = &action;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

std::string subtitle_of(const totp_state &s, const totp_params &params) {
    if (params.format == TOTP_FORMAT_STEAM) {
        return str_translate(s.host, s.instance, "Steam");
    }

    std::vector<std::string> parts;
    if (params.algorithm != TOTP_ALGORITHM_SHA1) {
        parts.emplace_back(totp_algorithm_name(params.algorithm));
    }

    if (params.digits != TOTP_DEFAULT_DIGITS) {
        const std::string digits = std::to_string(params.digits);
        const kbl_arg args[] = {{str_from("digits"), str_from(digits)}};
        parts.push_back(str_translate(s.host, s.instance, "{digits} digits", args));
    }

    if (params.period != TOTP_DEFAULT_PERIOD) {
        const std::string period = std::to_string(params.period);
        const kbl_arg args[] = {{str_from("period"), str_from(period)}};
        parts.push_back(str_translate(s.host, s.instance, "{period} s", args));
    }

    std::string out;
    for (const std::string &part : parts) {
        if (!out.empty()) {
            out.append(STR_SUBTITLE_SEPARATOR);
        }
        out.append(part);
    }

    return out;
}

// caller holds the mutex
void push_entries(const totp_state &s, u64 generation, std::string_view filter) {
    const std::string copy_label = str_translate(s.host, s.instance, "Copy code");
    const std::string copy_next_label = str_translate(s.host, s.instance, "Copy next code");
    const std::string lock_label = str_translate(s.host, s.instance, "Lock");

    std::vector<const totp_entry *> matched;
    const u32 cap = s.host->item_cap(s.instance);

    for (const totp_entry &entry : s.db.entries) {
        if (matched.size() >= cap) {
            break;
        }
        if (s.hide_obsolete && (entry.flags & TOTP_FLAG_OBSOLETE) != 0) {
            continue;
        }
        const kbl_str field = str_from(entry.label);
        if (s.host->filter_match(str_from(filter), &field, 1)) {
            matched.push_back(&entry);
        }
    }

    if (matched.empty()) {
        return;
    }

    // sized up front, items point into these
    std::vector<std::string> subtitles(matched.size());
    std::vector<std::string> images(matched.size());
    std::vector<kbl_action> actions(matched.size() * ENTRY_ACTIONS);
    std::vector<kbl_item> items(matched.size());

    for (std::size_t i = 0; i < matched.size(); ++i) {
        const totp_entry &entry = *matched[i];
        subtitles[i] = subtitle_of(s, entry.params);

        kbl_item &item = items[i];
        switch (entry.image_kind) {
            case TOTP_IMAGE_FILE:
                images[i] = str_path_join(s.database_dir, entry.image);
                item.image_kind = KBL_IMAGE_FILE;
                break;
            case TOTP_IMAGE_ICON:
                images[i] = entry.image;
                item.image_kind = KBL_IMAGE_ICON;
                break;
            case TOTP_IMAGE_TEXT:
                images[i] = entry.image;
                item.image_kind = KBL_IMAGE_TEXT;
                break;
            case TOTP_IMAGE_NONE:
            default:
                images[i] = s.image;
                item.image_kind = s.image_kind;
                break;
        }

        kbl_action *item_actions = &actions[i * ENTRY_ACTIONS];
        const kbl_str *ids[] = {&COPY_ID, &COPY_NEXT_ID, &LOCK_ID};
        const std::string *labels[] = {&copy_label, &copy_next_label, &lock_label};
        for (u32 a = 0; a < ENTRY_ACTIONS; ++a) {
            item_actions[a].label = str_from(*labels[a]);
            item_actions[a].kind = KBL_ACTION_INVOKE;
            item_actions[a].args = ids[a];
            item_actions[a].arg_count = 1;
        }

        item.key = str_from(entry.label);
        item.title = str_from(entry.label);
        item.subtitle = str_from(subtitles[i]);
        item.image = str_from(images[i]);
        item.actions = item_actions;
        item.action_count = ENTRY_ACTIONS;
    }

    s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
}

// false with the reason
bool read_settings(totp_state *s, std::string *error) {
    const kbl_host *host = s->host;
    kbl_instance *instance = s->instance;

    kbl_str value{};
    if (host->setting(instance, str_from("database"), 0, &value)) {
        s->database = str_setting_path(host, instance, "database");
        if (s->database.empty()) {
            *error = "database is empty or no valid path";
            return false;
        }
    } else {
        s->database = str_path_join(str_view(host->config_dir(instance)), DEFAULT_DATABASE);
    }

    s->database_dir = plugin_file_dir(s->database);

    if (!str_setting_int(host, instance, "lock_after_seconds", 1, &s->lock_after_seconds, error)) {
        return false;
    }

    if (!str_setting_bool(host, instance, "hide_obsolete", &s->hide_obsolete)) {
        *error = "hide_obsolete is neither true nor false";
        return false;
    }

    return str_setting_image(host, instance, "icon", DEFAULT_ICON, &s->image, &s->image_kind, error);
}

bool totp_create(const kbl_host *host, kbl_instance *instance, void **state) {
    if (sodium_init() < 0) {
        host->log(instance, str_from("libsodium failed to initialize"));
        return false;
    }

    totp_state *s = new (std::nothrow) totp_state{};

    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }

    s->host = host;
    s->instance = instance;

    std::string error;
    if (!read_settings(s, &error)) {
        host->log(instance, str_from(error));
        delete s;
        return false;
    }

    s->deadline_thread = std::thread{deadline_main, s};
    *state = s;
    return true;
}

void totp_destroy(void *state) {
    totp_state *s = static_cast<totp_state *>(state);
    {
        const std::lock_guard<std::mutex> lock{s->mutex};
        s->stopping = true;
        lock_now(s);
    }

    s->changed.notify_all();
    s->deadline_thread.join();
    delete s;
}

void totp_query(void *state, u64 generation, const kbl_match *match) {
    totp_state &s = *static_cast<totp_state *>(state);
    s.generation = generation;
    s.host->set_layout(s.instance, generation, KBL_LAYOUT_LIST);

    const bool captured = match->capture_count > 1 && match->capture_set[1];
    const std::string_view filter = captured ? str_view(match->captures[1]) : std::string_view{};

    const std::lock_guard<std::mutex> lock{s.mutex};
    lock_if_expired(&s);

    if (s.unlocked && !refresh(&s)) {
        return; // locked, and the reason is reported
    }

    if (s.unlocked) {
        push_entries(s, generation, filter);
        return;
    }

    std::vector<u8> bytes;
    plugin_file_id id;
    totp_header header;

    if (read_database(s, &bytes, &id, &header)) {
        push_unlock_item(s, generation);
    }
}

// hands the code of entry for the current or the next counter over as a sensitive copy
void follow_up_code(const totp_state &s, const totp_entry &entry, bool next) {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const s64 unix_time = std::chrono::duration_cast<std::chrono::seconds>(now).count();
    const u64 counter = totp_counter(unix_time, entry.params.period) + (next ? 1 : 0);

    char code[TOTP_MAX_CODE_LEN];
    const std::size_t len = totp_code(entry.params, entry.secret, counter, code);
    const std::string label = str_translate(s.host, s.instance, next ? "Copy next code" : "Copy code");
    const kbl_str arg{code, len};

    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_COPY;
    action.flags = KBL_ACTION_SENSITIVE;
    action.args = &arg;
    action.arg_count = 1;
    s.host->follow_up(s.instance, &action); // copies the bytes
    sodium_memzero(code, sizeof(code));
}

u32 copy_code(totp_state *s, std::string_view key, bool next) {
    const std::lock_guard<std::mutex> lock{s->mutex};
    lock_if_expired(s);
    if (!s->unlocked) {
        str_diagnostic(s->host, s->instance, s->generation, "The database is locked");
        return KBL_INVOKE_KEEP_RESULTS;
    }

    const auto found = std::find_if(s->db.entries.begin(), s->db.entries.end(), [key](const totp_entry &entry) {
        return entry.label == key;
    });

    if (found == s->db.entries.end()) {
        str_diagnostic(s->host, s->instance, s->generation, "The entry no longer exists");
        return KBL_INVOKE_KEEP_RESULTS;
    }

    follow_up_code(*s, *found, next);
    return KBL_INVOKE_HIDE;
}

u32 totp_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    totp_state *s = static_cast<totp_state *>(state);
    const std::string_view id = str_view(action_id);
    if (id == str_view(COPY_ID)) {
        return copy_code(s, str_view(item_key), false);
    }

    if (id == str_view(COPY_NEXT_ID)) {
        return copy_code(s, str_view(item_key), true);
    }

    if (id == str_view(LOCK_ID)) {
        const std::lock_guard<std::mutex> lock{s->mutex};
        lock_now(s);
        return KBL_INVOKE_KEEP_SHOWN;
    }

    return KBL_INVOKE_HIDE;
}

u32 totp_submit(void *state, kbl_str action_id, kbl_str, kbl_str input) {
    totp_state *s = static_cast<totp_state *>(state);
    if (str_view(action_id) != str_view(UNLOCK_ID)) {
        return KBL_INVOKE_HIDE;
    }

    std::vector<u8> bytes;
    plugin_file_id id;
    totp_header header;
    if (!read_database(*s, &bytes, &id, &header)) {
        return KBL_INVOKE_KEEP_RESULTS;
    }

    // the passphrase is read in place, the host's buffer is the only copy
    SecureBuffer key;
    totp_db_status status = totp_db_derive_key(str_view(input), header, &key);
    if (status != totp_db_status::ok) {
        report_status(*s, status);
        return KBL_INVOKE_KEEP_RESULTS;
    }

    totp_db db;
    std::string detail;
    status = totp_db_decrypt(bytes, header, key, &db, &detail);
    if (status != totp_db_status::ok) {
        report_status(*s, status, detail);
        return KBL_INVOKE_KEEP_RESULTS;
    }

    {
        const std::lock_guard<std::mutex> lock{s->mutex};
        s->key = std::move(key);
        s->db = std::move(db);
        s->file_id = id;
        s->unlocked = true;
        s->steady_deadline = std::chrono::steady_clock::now() + std::chrono::seconds{s->lock_after_seconds};
        s->wall_deadline = std::chrono::system_clock::now() + std::chrono::seconds{s->lock_after_seconds};
    }
    s->changed.notify_all();
    return KBL_INVOKE_KEEP_SHOWN;
}

constexpr kbl_plugin TOTP_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("totp");
    plugin.name = str_from("TOTP");
    plugin.description = str_from("One-time codes from an encrypted TOTP database");
    plugin.create = totp_create;
    plugin.destroy = totp_destroy;
    plugin.query = totp_query;
    plugin.invoke = totp_invoke;
    plugin.submit = totp_submit;
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &TOTP_PLUGIN;
}
