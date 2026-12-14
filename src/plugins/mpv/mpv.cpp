#include "core/plugin_abi.h"
#include "core/str.h"
#include "core/types.h"
#include "plugins/mpv/mpv_ipc.h"
#include "plugins/mpv/mpv_library.h"

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
#include "plugins/mpv/mpv_thumbs.h"
#endif

#ifdef KBD_LAUNCHER_MPV_ICU
#include "plugins/mpv/mpv_collate.h"
#endif

#include <algorithm>
#include <cstddef>
#include <new>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::string_view STATUS_KEY = "/status"; // no relative path starts with '/'
constexpr std::string_view VIDEO_ICON = "video-x-generic";
constexpr std::string_view PLAYING_ICON = "media-playback-pause";
constexpr std::string_view PAUSED_ICON = "media-playback-start";

constexpr kbl_str PLAY_ID = str_from("play");
constexpr kbl_str APPEND_ID = str_from("append");
constexpr kbl_str LOOP_ID = str_from("loop");
constexpr kbl_str PAUSE_ID = str_from("pause");

constexpr u32 DEFAULT_RANDOM_COUNT = 12;
constexpr u32 DEFAULT_TIMEOUT_MS = 200;
constexpr u32 MAX_SETTING_INT = 2147483647;
constexpr std::size_t PUSH_BATCH = 64;
constexpr u32 VIDEO_ACTIONS = 4;

enum class library_order {
    bytewise,
    filesystem,
    collate,
};

struct mpv_state final {
    const kbl_host *host;
    kbl_instance *instance;
    mpv_scan_rules scan;
    library_order order = library_order::bytewise;
    std::string socket;
    std::vector<std::string> player;
    std::vector<std::string> random_prefix; // words
    std::vector<std::string> status_query;  // words
    u32 random_count = DEFAULT_RANDOM_COUNT;
    u32 timeout_ms = DEFAULT_TIMEOUT_MS;
    bool append_keeps_shown = true;

    bool scanned = false;
    std::vector<mpv_video> library; // in the configured order
    std::vector<u32> library_index; // mpv_library_index of library
    std::mt19937_64 random;
#ifdef KBD_LAUNCHER_MPV_ICU
    mpv_collator *collator = nullptr; // with the collate order only
#endif
#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    mpv_thumbs *thumbs = nullptr;
#endif
};

void log_line(const mpv_state &s, const std::string &message) {
    s.host->log(s.instance, str_from(message));
}

std::string translate(const mpv_state &s, std::string_view text, std::span<const kbl_arg> args = {}) {
    return str_translate(s.host, s.instance, text, args);
}

void report(const mpv_state &s, u64 generation, std::string_view text, std::span<const kbl_arg> args = {}) {
    const std::string message = translate(s, text, args);
    s.host->diagnostic(s.instance, generation, str_from(message));
}

// every value of a setting, a scalar counting as a list of one
std::vector<std::string> setting_list(const kbl_host *host, kbl_instance *instance, std::string_view key) {
    std::vector<std::string> values;
    kbl_str value{};
    while (host->setting(instance, str_from(key), static_cast<u32>(values.size()), &value)) {
        values.emplace_back(str_view(value));
    }
    return values;
}

// false for a value that is not a decimal integer from 1 to MAX_SETTING_INT. an absent setting
// keeps out unchanged
bool read_int(const kbl_host *host, kbl_instance *instance, std::string_view key, u32 *out) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), 0, &value)) {
        return true;
    }
    const std::string_view text = str_view(value);
    if (text.empty() || text.size() > 10) {
        return false;
    }
    u64 parsed = 0;
    for (const char c : text) {
        if (!str_ascii_digit(c)) {
            return false;
        }
        parsed = parsed * 10 + static_cast<u64>(c - '0');
    }
    if (parsed < 1 || parsed > MAX_SETTING_INT) {
        return false;
    }
    *out = static_cast<u32>(parsed);
    return true;
}

// false for a value other than "true" or "false". an absent setting keeps out unchanged
bool read_bool(const kbl_host *host, kbl_instance *instance, std::string_view key, bool *out) {
    kbl_str value{};
    if (!host->setting(instance, str_from(key), 0, &value)) {
        return true;
    }
    const std::string_view text = str_view(value);
    if (text != "true" && text != "false") {
        return false;
    }
    *out = text == "true";
    return true;
}

std::vector<std::string> read_words(
    const kbl_host *host, kbl_instance *instance, std::string_view key, std::string_view fallback) {
    kbl_str value{};
    const std::string_view text = host->setting(instance, str_from(key), 0, &value) ? str_view(value) : fallback;
    std::vector<std::string> words;

    for (const std::string_view word : str_words(text)) {
        words.emplace_back(word);
    }

    return words;
}

// false with the reason in error
bool read_order(const kbl_host *host, kbl_instance *instance, mpv_state *s, std::string *error) {
    kbl_str value{};
    if (!host->setting(instance, str_from("order"), 0, &value)) {
        return true;
    }

    const std::string_view text = str_view(value);
    if (text == "bytewise") {
        s->order = library_order::bytewise;
        return true;
    }
    if (text == "filesystem") {
        s->order = library_order::filesystem;
        return true;
    }
    if (text != "collate") {
        *error = "order is neither \"bytewise\", \"filesystem\" nor \"collate\"";
        return false;
    }

#ifdef KBD_LAUNCHER_MPV_ICU
    s->order = library_order::collate;
    std::string tag;
    std::string_view source = "no preferred language";
    if (host->setting(instance, str_from("collation"), 0, &value)) {
        tag = str_view(value);
        source = "the collation setting";
    } else if (host->language(instance, 0, &value)) {
        tag = str_view(value);
        source = "the preferred languages";
    }

    std::string data_locale;
    s->collator = mpv_collator_open(tag, &data_locale, error);
    if (s->collator == nullptr) {
        return false;
    }

    // ICU falls back silently, the logged data locale is the only sign of a missing tailoring
    log_line(
        *s, "collate order: tag \"" +
                tag +
                "\" from " +
                std::string{source} +
                ", ICU collation data \"" +
                data_locale +
                "\"");
    return true;
#else
    *error = "order \"collate\" needs ICU, which this build lacks";
    return false;
#endif
}

// false with the reason in error
bool read_settings(const kbl_host *host, kbl_instance *instance, mpv_state *s, std::string *error) {
    s->scan.root = str_setting_path(host, instance, "root");
    if (s->scan.root.empty()) {
        *error = "root is required";
        return false;
    }

    s->socket = str_setting_path(host, instance, "socket");
    if (s->socket.empty()) {
        *error = "socket is required";
        return false;
    }

    s->scan.extensions = setting_list(host, instance, "extensions");
    if (!read_bool(host, instance, "hide_dot_directories", &s->scan.hide_dot_directories)) {
        *error = "hide_dot_directories is neither \"true\" nor \"false\"";
        return false;
    }

    if (!read_order(host, instance, s, error)) {
        return false;
    }

    s->player = setting_list(host, instance, "player");
    if (s->player.empty()) {
        s->player.emplace_back("mpv");
    }

    if (s->player[0].empty()) {
        *error = "player starts with an empty program";
        return false;
    }

    s->random_prefix = read_words(host, instance, "random_prefix", "mpv random");
    s->status_query = read_words(host, instance, "status_query", "mpv");

    if (!read_int(host, instance, "random_count", &s->random_count)) {
        *error = "random_count is not a decimal integer from 1 to 2147483647";
        return false;
    }

    if (!read_int(host, instance, "timeout_ms", &s->timeout_ms)) {
        *error = "timeout_ms is not a decimal integer from 1 to 2147483647";
        return false;
    }

    if (!read_bool(host, instance, "append_keeps_shown", &s->append_keeps_shown)) {
        *error = "append_keeps_shown is neither \"true\" nor \"false\"";
        return false;
    }

    return true;
}

// false after reporting why the library holds nothing
bool ensure_library(mpv_state *s, u64 generation) {
    if (s->scanned) {
        return true;
    }

    if (s->scan.extensions.empty()) {
        report(*s, generation, "No extensions are set, which leaves the library empty");
        return false;
    }

    std::string cause;
    std::vector<std::string> skipped;
    if (!mpv_library_scan(s->scan, &s->library, &cause, &skipped)) {
        log_line(*s, cause);
        const kbl_arg args[] = {{str_from("root"), str_from(s->scan.root)}};
        report(*s, generation, "Cannot read the library at {root}", args);
        return false;
    }

    for (const std::string &reason : skipped) {
        log_line(*s, "skipped: " + reason);
    }

    switch (s->order) {
        case library_order::filesystem:
            break;
#ifdef KBD_LAUNCHER_MPV_ICU
        case library_order::collate: {
            std::string sort_cause;
            if (mpv_collator_sort(s->collator, &s->library, &sort_cause)) {
                break;
            }
            log_line(*s, sort_cause + ", ordering bytewise");
            mpv_library_sort_paths(&s->library);
            break;
        }
#endif
        case library_order::bytewise:
        default:
            mpv_library_sort_paths(&s->library);
            break;
    }

    s->library_index = mpv_library_index(s->library);
    s->scanned = true;
    return true;
}

const mpv_video *find_video(const mpv_state &s, std::string_view key) {
    return mpv_library_find(s.library, s.library_index, key);
}

std::string source_path(const mpv_state &s, const mpv_video &video) {
    return str_path_join(s.scan.root, video.path);
}

std::string directory_path(const mpv_state &s, const mpv_video &video) {
    if (video.name_offset == 0) {
        return s.scan.root;
    }
    return str_path_join(s.scan.root, std::string_view{video.path}.substr(0, video.name_offset - 1));
}

enum class query_mode {
    search,
    random,
    status,
};

bool words_start_with(std::span<const std::string_view> words, std::span<const std::string> prefix) {
    if (words.size() < prefix.size()) {
        return false;
    }

    for (std::size_t i = 0; i < prefix.size(); ++i) {
        if (!str_ascii_iequal(words[i], prefix[i])) {
            return false;
        }
    }

    return true;
}

// the mode and the words that filter
query_mode select_mode(const mpv_state &s, std::span<const std::string_view> words, std::string *filter) {
    query_mode mode = query_mode::search;
    std::size_t skip = 0;

    if (words.size() == s.status_query.size() && words_start_with(words, s.status_query)) {
        mode = query_mode::status;
    } else if (words_start_with(words, s.random_prefix)) {
        mode = query_mode::random;
        skip = s.random_prefix.size();
    }

    for (std::size_t i = skip; i < words.size(); ++i) {
        if (!filter->empty()) {
            filter->push_back(' ');
        }
        filter->append(words[i]);
    }

    return mode;
}

bool video_matches(const mpv_state &s, const mpv_video &video, std::string_view filter) {
    const kbl_str field = str_from(mpv_video_stem(video));
    return s.host->filter_match(str_from(filter), &field, 1);
}

struct video_labels final {
    std::string play;
    std::string append;
    std::string loop;
    std::string open_directory;
};

// pushes the videos in order, in batches that stop once the generation is canceled
void push_videos(
    const mpv_state &s, u64 generation, std::span<const mpv_video *const> videos, std::string_view completion) {
    const video_labels labels{translate(s, "Play"), translate(s, "Add to playlist"), translate(s, "Play in a loop"),
        translate(s, "Open directory")};

    for (std::size_t start = 0; start < videos.size(); start += PUSH_BATCH) {
        if (s.host->is_canceled(s.instance, generation)) {
            return;
        }

        const std::size_t count = std::min(PUSH_BATCH, videos.size() - start);

        // sized up front, since items point into the directories and actions
        std::vector<std::string> directories(count);
        std::vector<kbl_str> directory_strs(count);
        std::vector<kbl_action> actions(count * VIDEO_ACTIONS);
        std::vector<kbl_item> items(count);

        for (std::size_t i = 0; i < count; ++i) {
            const mpv_video &video = *videos[start + i];
            directories[i] = directory_path(s, video);
            directory_strs[i] = str_from(directories[i]);

            kbl_action *item_actions = &actions[i * VIDEO_ACTIONS];
            const auto set_action = [](kbl_action *action, std::string_view label, u32 kind, const kbl_str *arg) {
                action->label = str_from(label);
                action->kind = kind;
                action->args = arg;
                action->arg_count = 1;
            };
            set_action(&item_actions[0], labels.play, KBL_ACTION_INVOKE, &PLAY_ID);
            set_action(&item_actions[1], labels.append, KBL_ACTION_INVOKE, &APPEND_ID);
            set_action(&item_actions[2], labels.loop, KBL_ACTION_INVOKE, &LOOP_ID);
            set_action(&item_actions[3], labels.open_directory, KBL_ACTION_OPEN, &directory_strs[i]);

            kbl_item &item = items[i];
            item.key = str_from(video.path);
            item.title = str_from(mpv_video_name(video));
            item.subtitle = str_from(video.path);
            item.image = str_from(VIDEO_ICON);
            item.image_kind = KBL_IMAGE_ICON;
            item.completion = str_from(completion);
            item.actions = item_actions;
            item.action_count = VIDEO_ACTIONS;
        }

        s.host->push_items(s.instance, generation, items.data(), static_cast<u32>(items.size()));
    }
}

void push_status(const mpv_state &s, u64 generation) {
    mpv_status status;
    std::string cause;

    const mpv_ipc_result result = mpv_ipc_status(s.socket, s.timeout_ms, &status, &cause);

    if (result != mpv_ipc_result::ok) {
        log_line(s, cause);
        const kbl_arg args[] = {{str_from("socket"), str_from(s.socket)}};
        report(
            s, generation,
            result == mpv_ipc_result::unreachable ? "mpv is not reachable at {socket}"
                                                  : "mpv at {socket} doesn't answer",
            args);
        return;
    }

    const std::string title = status.has_title ? status.title : translate(s, "Nothing is playing");
    const std::string subtitle = translate(s, status.paused ? "Paused" : "Playing");
    const std::string label = translate(s, "Toggle pause");

    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_INVOKE;
    action.args = &PAUSE_ID;
    action.arg_count = 1;

    kbl_item item{};
    item.key = str_from(STATUS_KEY);
    item.title = str_from(title);
    item.subtitle = str_from(subtitle);
    item.image = str_from(status.paused ? PAUSED_ICON : PLAYING_ICON);
    item.image_kind = KBL_IMAGE_ICON;
    item.actions = &action;
    item.action_count = 1;
    s.host->push_items(s.instance, generation, &item, 1);
}

void query_search(const mpv_state &s, u64 generation, std::string_view filter, u32 cap) {
    std::vector<const mpv_video *> matched;

    for (const mpv_video &video : s.library) {
        if (matched.size() >= cap) {
            break;
        }
        if (video_matches(s, video, filter)) {
            matched.push_back(&video);
        }
    }

    push_videos(s, generation, matched, {});
}

// a partial Fisher-Yates shuffle draws count distinct matches uniformly, in draw order
void query_random(mpv_state *s, u64 generation, std::string_view filter, std::string_view query, u32 cap) {
    std::vector<const mpv_video *> matched;
    for (const mpv_video &video : s->library) {
        if (video_matches(*s, video, filter)) {
            matched.push_back(&video);
        }
    }

    const std::size_t count = std::min<std::size_t>({matched.size(), s->random_count, cap});
    for (std::size_t i = 0; i < count; ++i) {
        std::uniform_int_distribution<std::size_t> pick{i, matched.size() - 1};
        std::swap(matched[i], matched[pick(s->random)]);
    }

    matched.resize(count);

    // Tab on the unchanged query starts a new draw
    push_videos(*s, generation, matched, query);
}

// replaces a running mpv with a new one through the follow-up spawn
void play(const mpv_state &s, const std::string &source, bool loop) {
    std::string cause;
    if (mpv_ipc_quit(s.socket, s.timeout_ms, &cause) == mpv_ipc_result::failed) {
        log_line(s, cause + ", starting anyway");
    }

    const std::string ipc_server = "--input-ipc-server=" + s.socket;
    std::vector<kbl_str> argv;
    for (const std::string &arg : s.player) {
        argv.push_back(str_from(arg));
    }

    argv.push_back(str_from(ipc_server));
    if (loop) {
        argv.push_back(str_from("--loop-file=inf"));
    }

    argv.push_back(str_from(source));

    kbl_action action{};
    action.label = str_from("Play");
    action.kind = KBL_ACTION_SPAWN;
    action.args = argv.data();
    action.arg_count = static_cast<u32>(argv.size());
    s.host->follow_up(s.instance, &action);
}

void append(const mpv_state &s, const std::string &source) {
    std::string cause;
    const std::string_view command[] = {"loadfile", source, "append-play"};

    switch (mpv_ipc_command(s.socket, s.timeout_ms, command, &cause)) {
        case mpv_ipc_result::ok:
            break;
        case mpv_ipc_result::unreachable:
            play(s, source, false);
            break;
        case mpv_ipc_result::failed:
        default:
            log_line(s, cause);
            break;
    }
}

void toggle_pause(const mpv_state &s) {
    std::string cause;
    const std::string_view command[] = {"cycle", "pause"};

    if (mpv_ipc_command(s.socket, s.timeout_ms, command, &cause) != mpv_ipc_result::ok) {
        log_line(s, cause);
    }
}

void destroy_state(mpv_state *s) {
#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    mpv_thumbs_stop(s->thumbs);
#endif
#ifdef KBD_LAUNCHER_MPV_ICU
    mpv_collator_close(s->collator);
#endif
    delete s;
}

bool mpv_create(const kbl_host *host, kbl_instance *instance, void **state) {
    mpv_state *s = new (std::nothrow) mpv_state{};
    if (s == nullptr) {
        host->log(instance, str_from("out of memory"));
        return false;
    }

    s->host = host;
    s->instance = instance;
    std::string error;

    if (!read_settings(host, instance, s, &error)) {
        host->log(instance, str_from(error));
        destroy_state(s);
        return false;
    }

    std::random_device device;
    std::seed_seq seed{device(), device(), device(), device()};
    s->random.seed(seed);

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    s->thumbs = mpv_thumbs_start(host, instance, std::string{str_view(host->private_dir(instance))});
    if (s->thumbs == nullptr) {
        host->log(instance, str_from("out of memory"));
        destroy_state(s);
        return false;
    }
#endif
    *state = s;
    return true;
}

void mpv_destroy(void *state) {
    destroy_state(static_cast<mpv_state *>(state));
}

void mpv_query(void *state, u64 generation, const kbl_match *match) {
    mpv_state *s = static_cast<mpv_state *>(state);
    s->host->set_layout(s->instance, generation, KBL_LAYOUT_GRID);

    const std::string_view query = str_view(match->query);
    const std::vector<std::string_view> words = str_words(query);
    std::string filter;
    const query_mode mode = select_mode(*s, words, &filter);
    u32 cap = s->host->item_cap(s->instance);

    if (mode == query_mode::status && cap > 0) {
        push_status(*s, generation);
        --cap;
    }
    if (cap == 0 || !ensure_library(s, generation)) {
        return;
    }
    if (mode == query_mode::random) {
        query_random(s, generation, filter, query, cap);
    } else {
        query_search(*s, generation, filter, cap);
    }
}

u32 mpv_invoke(void *state, kbl_str action_id, kbl_str item_key) {
    const mpv_state &s = *static_cast<const mpv_state *>(state);
    const std::string_view id = str_view(action_id);
    if (id == str_view(PAUSE_ID)) {
        toggle_pause(s);
        return KBL_INVOKE_KEEP_SHOWN;
    }

    const mpv_video *video = find_video(s, str_view(item_key));
    if (video == nullptr) {
        log_line(s, "no video " + std::string{str_view(item_key)} + " in the library");
        return KBL_INVOKE_HIDE;
    }
    const std::string source = source_path(s, *video);

    if (id == str_view(PLAY_ID)) {
        play(s, source, false);
    } else if (id == str_view(LOOP_ID)) {
        play(s, source, true);
    } else if (id == str_view(APPEND_ID)) {
        append(s, source);
        // the host ignores the disposition when the append fell back to a follow-up play
        // nothing shown changes, and a re-run would replace the random picks
        return s.append_keeps_shown ? KBL_INVOKE_KEEP_RESULTS : KBL_INVOKE_HIDE;
    } else {
        log_line(s, "unknown action " + std::string{id});
    }

    return KBL_INVOKE_HIDE;
}

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
void mpv_visible(void *state, u64 generation, const kbl_str *keys, u32 count) {
    const mpv_state &s = *static_cast<const mpv_state *>(state);
    std::vector<mpv_thumb_request> requests;
    for (u32 i = 0; i < count; ++i) {
        const mpv_video *video = find_video(s, str_view(keys[i]));
        if (video != nullptr) {
            requests.push_back(mpv_thumb_request{video->path, source_path(s, *video)});
        }
    }
    mpv_thumbs_request(s.thumbs, generation, requests);
}
#endif

constexpr kbl_plugin MPV_PLUGIN = [] {
    kbl_plugin plugin{};
    plugin.abi_version = KBL_ABI_VERSION;
    plugin.id = str_from("mpv");
    plugin.name = str_from("mpv");
    plugin.description = str_from("Search, draw and play videos in mpv");
    plugin.create = mpv_create;
    plugin.destroy = mpv_destroy;
    plugin.query = mpv_query;
    plugin.invoke = mpv_invoke;
#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    plugin.visible = mpv_visible;
#endif
    return plugin;
}();

} // namespace

const kbl_plugin *kbl_plugin_entry() {
    return &MPV_PLUGIN;
}
