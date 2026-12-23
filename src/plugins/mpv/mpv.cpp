#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "plugins/mpv/mpv_ipc.h"
#include "plugins/mpv/mpv_library.h"

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
#include "plugins/mpv/mpv_thumbs.h"
#endif

#include "plugins/mpv/mpv_collate.h"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <new>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

// no relative path starts with '/'
constexpr std::string_view STATUS_KEY = "/status";
constexpr std::string_view NEXT_KEY = "/next";
constexpr std::string_view PREVIOUS_KEY = "/previous";
constexpr std::string_view PLAYLIST_KEY_PREFIX = "/playlist/";

constexpr std::string_view VIDEO_ICON = "video-x-generic";
constexpr std::string_view PLAYING_ICON = "media-playback-pause";
constexpr std::string_view PAUSED_ICON = "media-playback-start";
constexpr std::string_view NEXT_ICON = "media-skip-forward";
constexpr std::string_view PREVIOUS_ICON = "media-skip-backward";

constexpr kbl_str PLAY_ID = str_from("play");
constexpr kbl_str APPEND_ID = str_from("append");
constexpr kbl_str LOOP_ID = str_from("loop");
constexpr kbl_str PAUSE_ID = str_from("pause");
constexpr kbl_str NEXT_ID = str_from("next");
constexpr kbl_str PREVIOUS_ID = str_from("previous");
constexpr kbl_str JUMP_ID = str_from("jump");
constexpr kbl_str REMOVE_ID = str_from("remove");

constexpr u32 DEFAULT_RANDOM_COUNT = 12;
constexpr u32 DEFAULT_TIMEOUT_MS = 200;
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
    u32 random_repeat_delay = 0;
    u32 timeout_ms = DEFAULT_TIMEOUT_MS;
    bool append_keeps_shown = true;

    bool scanned = false;
    std::vector<mpv_video> library; // in the configured order
    std::vector<u32> library_index; // mpv_library_index of library
    std::mt19937_64 random;
    u64 random_generation = 0;
    std::unordered_map<std::string_view, u64> random_shown;
    mpv_collator *collator = nullptr; // with the collate order only
#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    mpv_thumbs *thumbs = nullptr;
#endif
};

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
    const std::string line = "collate order: tag \"" +
                             tag +
                             "\" from " +
                             std::string{source} +
                             ", ICU collation data \"" +
                             data_locale +
                             "\"";
    s->host->log(s->instance, str_from(line));
    return true;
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

    s->scan.extensions = str_setting_list(host, instance, "extensions");
    if (!str_setting_bool(host, instance, "hide_dot_directories", &s->scan.hide_dot_directories)) {
        *error = "hide_dot_directories is neither \"true\" nor \"false\"";
        return false;
    }

    if (!read_order(host, instance, s, error)) {
        return false;
    }

    s->player = str_setting_list(host, instance, "player");
    if (s->player.empty()) {
        s->player.emplace_back("mpv");
    }

    if (s->player[0].empty()) {
        *error = "player starts with an empty program";
        return false;
    }

    s->random_prefix = read_words(host, instance, "random_prefix", "mpv random");
    s->status_query = read_words(host, instance, "status_query", "mpv");

    if (!str_setting_int(host, instance, "random_count", 1, &s->random_count, error)) {
        return false;
    }

    if (!str_setting_int(host, instance, "random_repeat_delay", 0, &s->random_repeat_delay, error)) {
        return false;
    }

    if (!str_setting_int(host, instance, "timeout_ms", 1, &s->timeout_ms, error)) {
        return false;
    }

    if (!str_setting_bool(host, instance, "append_keeps_shown", &s->append_keeps_shown)) {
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
        str_diagnostic(s->host, s->instance, generation, "No extensions are set, which leaves the library empty");
        return false;
    }

    std::string cause;
    std::vector<std::string> skipped;
    if (!mpv_library_scan(s->scan, &s->library, &cause, &skipped)) {
        s->host->log(s->instance, str_from(cause));
        const kbl_arg args[] = {{str_from("root"), str_from(s->scan.root)}};
        str_diagnostic(s->host, s->instance, generation, "Cannot read the library at {root}", args);
        return false;
    }

    for (const std::string &reason : skipped) {
        s->host->log(s->instance, str_from("skipped: " + reason));
    }

    switch (s->order) {
        case library_order::filesystem:
            break;
        case library_order::collate: {
            std::string sort_cause;
            if (mpv_collator_sort(s->collator, &s->library, &sort_cause)) {
                break;
            }
            s->host->log(s->instance, str_from(sort_cause + ", ordering bytewise"));
            mpv_library_sort_paths(&s->library);
            break;
        }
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

// path relative to the root when it lies below it, otherwise path unchanged
std::string_view below_root(const mpv_state &s, std::string_view path) {
    const std::string_view root = s.scan.root;
    if (!path.starts_with(root)) {
        return path;
    }

    std::string_view rest = path.substr(root.size());
    if (!root.ends_with('/')) {
        if (!rest.starts_with('/')) {
            return path; // a sibling such as /videos-old below a root of /videos
        }
        rest.remove_prefix(1);
    }
    return rest.empty() ? path : rest;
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
    const video_labels labels{str_translate(s.host, s.instance, "Play"),
        str_translate(s.host, s.instance, "Add to playlist"), str_translate(s.host, s.instance, "Play in a loop"),
        str_translate(s.host, s.instance, "Open directory")};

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

// the prefix, the index, '/' and the filename. the filename ties a key to one video across
// generations, which the thumbnail pool relies on when the playlist changes
std::string playlist_key(std::size_t index, std::string_view filename) {
    return std::string{PLAYLIST_KEY_PREFIX} + std::to_string(index) + "/" + std::string{filename};
}

// false for keys that playlist_key didn't produce
bool parse_playlist_key(std::string_view key, std::size_t *index, std::string_view *filename) {
    if (!key.starts_with(PLAYLIST_KEY_PREFIX)) {
        return false;
    }

    key.remove_prefix(PLAYLIST_KEY_PREFIX.size());
    const char *const end = key.data() + key.size();
    const std::from_chars_result parsed = std::from_chars(key.data(), end, *index);
    if (parsed.ec != std::errc{} || parsed.ptr == key.data() || parsed.ptr == end || *parsed.ptr != '/') {
        return false;
    }

    *filename = key.substr(static_cast<std::size_t>(parsed.ptr + 1 - key.data()));
    return true;
}

// a title shown in status mode, without a trailing listed extension and its dot
std::string_view status_title(const mpv_state &s, std::string_view title) {
    const std::size_t stem_len = mpv_listed_stem_len(title, s.scan.extensions);
    return stem_len == 0 ? title : title.substr(0, stem_len);
}

// the entry's title, else the last component of its filename, which may be a URL
std::string_view playlist_entry_name(const mpv_state &s, const mpv_playlist_entry &entry) {
    if (!entry.title.empty()) {
        return status_title(s, entry.title);
    }
    const std::string_view filename = entry.filename;
    const std::size_t slash = filename.rfind('/');
    if (slash == std::string_view::npos || slash + 1 == filename.size()) {
        return status_title(s, filename);
    }
    return status_title(s, filename.substr(slash + 1));
}

kbl_action invoke_action(std::string_view label, const kbl_str *id) {
    kbl_action action{};
    action.label = str_from(label);
    action.kind = KBL_ACTION_INVOKE;
    action.args = id;
    action.arg_count = 1;
    return action;
}

kbl_item icon_item(std::string_view key, std::string_view title, std::string_view subtitle, std::string_view icon) {
    kbl_item item{};
    item.key = str_from(key);
    item.title = str_from(title);
    item.subtitle = str_from(subtitle);
    item.image = str_from(icon);
    item.image_kind = KBL_IMAGE_ICON;
    return item;
}

// the status item, Next and Previous where the current entry has that neighbor, then with two or
// more playlist entries one item per entry, up to cap items in total
void push_status(const mpv_state &s, u64 generation, std::string_view query, u32 cap) {
    mpv_status status;
    std::string cause;

    const mpv_ipc_result result = mpv_ipc_status(s.socket, s.timeout_ms, &status, &cause);

    if (result != mpv_ipc_result::ok) {
        s.host->log(s.instance, str_from(cause));
        const kbl_arg args[] = {{str_from("socket"), str_from(s.socket)}};
        str_diagnostic(
            s.host, s.instance, generation,
            result == mpv_ipc_result::unreachable ? "mpv is not reachable at {socket}"
                                                  : "mpv at {socket} doesn't answer",
            args);
        return;
    }

    const std::span<const mpv_playlist_entry> playlist = status.playlist;
    std::size_t current = playlist.size();
    for (std::size_t i = 0; i < playlist.size(); ++i) {
        if (playlist[i].current) {
            current = i;
            break;
        }
    }

    // right after Next or Previous, media-title may still describe the entry being left
    std::string title;
    if (current < playlist.size() && !playlist[current].playing) {
        title = playlist_entry_name(s, playlist[current]);
    } else if (status.has_title) {
        title = status_title(s, status.title);
    } else {
        title = str_translate(s.host, s.instance, "Nothing is playing");
    }

    const std::string subtitle = str_translate(s.host, s.instance, status.paused ? "Paused" : "Playing");
    const std::string pause_label = str_translate(s.host, s.instance, "Toggle pause");
    const std::string next_label = str_translate(s.host, s.instance, "Next");
    const std::string previous_label = str_translate(s.host, s.instance, "Previous");
    const std::string jump_label = str_translate(s.host, s.instance, "Jump to");
    const std::string remove_label = str_translate(s.host, s.instance, "Remove from playlist");
    const std::string_view status_icon = status.paused ? PAUSED_ICON : PLAYING_ICON;

    const kbl_action remove_action = invoke_action(remove_label, &REMOVE_ID);
    const kbl_action status_actions[] = {invoke_action(pause_label, &PAUSE_ID), remove_action};
    const kbl_action next_action = invoke_action(next_label, &NEXT_ID);
    const kbl_action previous_action = invoke_action(previous_label, &PREVIOUS_ID);
    const kbl_action entry_actions[] = {invoke_action(jump_label, &JUMP_ID), remove_action};

    const std::size_t entry_count = playlist.size() >= 2 ? std::min<std::size_t>(playlist.size(), cap) : 0;
    std::vector<std::string> keys(entry_count); // items point into the keys
    std::vector<kbl_item> items;
    items.reserve(3 + entry_count);

    kbl_item &status_item = items.emplace_back(icon_item(STATUS_KEY, title, subtitle, status_icon));
    status_item.actions = status_actions;
    status_item.action_count = playlist.size() >= 2 ? 2 : 1;

    // without a current entry, neither neighbor is known
    if (current + 1 < playlist.size()) {
        const std::string_view next_name = playlist_entry_name(s, playlist[current + 1]);
        kbl_item &next_item = items.emplace_back(icon_item(NEXT_KEY, next_label, next_name, NEXT_ICON));
        next_item.actions = &next_action;
        next_item.action_count = 1;
    }
    if (current > 0 && current < playlist.size()) {
        const std::string_view previous_name = playlist_entry_name(s, playlist[current - 1]);
        kbl_item &previous_item =
            items.emplace_back(icon_item(PREVIOUS_KEY, previous_label, previous_name, PREVIOUS_ICON));
        previous_item.actions = &previous_action;
        previous_item.action_count = 1;
    }

    for (std::size_t i = 0; i < entry_count; ++i) {
        const mpv_playlist_entry &entry = playlist[i];
        keys[i] = playlist_key(i, entry.filename);
        kbl_item &entry_item = items.emplace_back(icon_item(
            keys[i], playlist_entry_name(s, entry), below_root(s, entry.filename),
            i == current ? status_icon : VIDEO_ICON));

        entry_item.flags = i == current ? KBL_ITEM_HIGHLIGHT : 0;
        entry_item.actions = entry_actions;
        entry_item.action_count = 2;
    }

    // Tab on the unchanged query refreshes the list
    for (kbl_item &item : items) {
        item.completion = str_from(query);
    }

    const u32 count = static_cast<u32>(std::min<std::size_t>(items.size(), cap));
    s.host->push_items(s.instance, generation, items.data(), count);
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

void query_random(mpv_state *s, u64 generation, std::string_view filter, std::string_view query, u32 cap) {
    std::vector<const mpv_video *> matched;
    for (const mpv_video &video : s->library) {
        if (video_matches(*s, video, filter)) {
            matched.push_back(&video);
        }
    }

    const u64 current = s->random_generation + 1;
    const auto available_end = std::partition(matched.begin(), matched.end(), [s, current](const mpv_video *video) {
        const auto shown = s->random_shown.find(mpv_video_filename(*video));
        return shown == s->random_shown.end() || current - shown->second > s->random_repeat_delay;
    });
    const std::size_t available = static_cast<std::size_t>(available_end - matched.begin());

    const std::size_t count = std::min<std::size_t>({matched.size(), s->random_count, cap});
    std::vector<const mpv_video *> selected;
    std::unordered_set<std::string_view> filenames;
    for (std::size_t i = 0; i < matched.size() && selected.size() < count; ++i) {
        const std::size_t end = i < available ? available : matched.size();
        std::uniform_int_distribution<std::size_t> pick{i, end - 1};
        std::swap(matched[i], matched[pick(s->random)]);
        if (filenames.insert(mpv_video_filename(*matched[i])).second) {
            selected.push_back(matched[i]);
        }
    }

    push_videos(*s, generation, selected, query);

    if (s->random_repeat_delay == 0 || s->host->is_canceled(s->instance, generation)) {
        return;
    }

    s->random_generation = current;
    for (const mpv_video *video : selected) {
        s->random_shown[mpv_video_filename(*video)] = current;
    }
}

// replaces a running mpv with a new one through the follow-up spawn
void play(const mpv_state &s, const std::string &source, bool loop) {
    std::string cause;
    if (mpv_ipc_quit(s.socket, s.timeout_ms, &cause) == mpv_ipc_result::failed) {
        s.host->log(s.instance, str_from(cause + ", starting anyway"));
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
            s.host->log(s.instance, str_from(cause));
            break;
    }
}

// the command behind a status mode action, empty for other actions
std::span<const std::string_view> control_command(std::string_view id) {
    static constexpr std::string_view PAUSE_COMMAND[] = {"cycle", "pause"};
    static constexpr std::string_view NEXT_COMMAND[] = {"playlist-next"};
    static constexpr std::string_view PREVIOUS_COMMAND[] = {"playlist-prev"};

    if (id == str_view(PAUSE_ID)) {
        return PAUSE_COMMAND;
    }
    if (id == str_view(NEXT_ID)) {
        return NEXT_COMMAND;
    }
    if (id == str_view(PREVIOUS_ID)) {
        return PREVIOUS_COMMAND;
    }
    return {};
}

// a command whose failure is only logged
void send_command(const mpv_state &s, std::span<const std::string_view> command) {
    std::string cause;
    if (mpv_ipc_command(s.socket, s.timeout_ms, command, &cause) != mpv_ipc_result::ok) {
        s.host->log(s.instance, str_from(cause));
    }
}

void destroy_state(mpv_state *s) {
#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
    mpv_thumbs_stop(s->thumbs);
#endif
    mpv_collator_close(s->collator);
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
    const std::string_view query = str_view(match->query);
    const std::vector<std::string_view> words = str_words(query);
    std::string filter;
    const query_mode mode = select_mode(*s, words, &filter);
    const u32 cap = s->host->item_cap(s->instance);

    if (mode == query_mode::status) {
        s->host->set_layout(s->instance, generation, KBL_LAYOUT_LIST);
        if (cap > 0) {
            push_status(*s, generation, query, cap);
        }
        return;
    }

    s->host->set_layout(s->instance, generation, KBL_LAYOUT_GRID);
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

    // the re-run status query shows the new state
    const std::span<const std::string_view> control = control_command(id);
    if (!control.empty()) {
        send_command(s, control);
        return KBL_INVOKE_KEEP_SHOWN;
    }

    const bool jump = id == str_view(JUMP_ID);
    if (jump || id == str_view(REMOVE_ID)) {
        const std::string_view key = str_view(item_key);
        std::string target = "current";
        std::size_t index = 0;
        std::string_view filename;
        if (parse_playlist_key(key, &index, &filename)) {
            target = std::to_string(index);
        } else if (jump || key != STATUS_KEY) {
            s.host->log(s.instance, str_from("no playlist entry " + std::string{key}));
            return KBL_INVOKE_KEEP_SHOWN;
        }
        const std::string_view command[] = {jump ? "playlist-play-index" : "playlist-remove", target};
        send_command(s, command);
        return KBL_INVOKE_KEEP_SHOWN;
    }

    const mpv_video *video = find_video(s, str_view(item_key));
    if (video == nullptr) {
        s.host->log(s.instance, str_from("no video " + std::string{str_view(item_key)} + " in the library"));
        return KBL_INVOKE_HIDE;
    }
    const std::string source = source_path(s, *video);

    if (id == str_view(PLAY_ID)) {
        play(s, source, false);
    } else if (id == str_view(LOOP_ID)) {
        play(s, source, true);
    } else if (id == str_view(APPEND_ID)) {
        append(s, source);
        return s.append_keeps_shown ? KBL_INVOKE_KEEP_RESULTS : KBL_INVOKE_HIDE;
    } else {
        s.host->log(s.instance, str_from("unknown action " + std::string{id}));
    }

    return KBL_INVOKE_HIDE;
}

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS
void mpv_visible(void *state, u64 generation, const kbl_str *keys, u32 count) {
    const mpv_state &s = *static_cast<const mpv_state *>(state);
    std::vector<mpv_thumb_request> requests;
    for (u32 i = 0; i < count; ++i) {
        const std::string_view key = str_view(keys[i]);

        // playlist entries need no library scan, a filename below the root is enough
        std::size_t index = 0;
        std::string_view filename;
        if (parse_playlist_key(key, &index, &filename)) {
            if (below_root(s, filename).size() != filename.size()) {
                requests.push_back(mpv_thumb_request{key, std::string{filename}});
            }
            continue;
        }

        const mpv_video *video = find_video(s, key);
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
