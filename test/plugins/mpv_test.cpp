#include "core/paths.h"
#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "plugin_abi.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {

using steady_clock = std::chrono::steady_clock;

// a scratch directory with a library below videos/, the socket path and a private directory
struct mpv_fixture final {
    test_scratch_dir scratch;
    std::string root = paths_join(this->scratch.path, "videos");
    std::string socket = paths_join(this->scratch.path, "mpv.sock");
    std::string private_dir = paths_join(this->scratch.path, "private");
    test_recorder rec;

    explicit mpv_fixture(std::initializer_list<std::string_view> files) {
        std::string error;
        REQUIRE(paths_make_dirs(this->private_dir, &error));
        REQUIRE(paths_make_dirs(this->root, &error));
        for (const std::string_view file : files) {
            this->add(file);
        }
        this->rec.plugin = "mpv";
        this->rec.private_dir = this->private_dir;
        this->rec.settings = {
            {"root", this->root},
            {"socket", this->socket},
            {"extensions", "mkv"},
            {"extensions", "mp4"},
            {"extensions", "webm"},
        };
    }

    void add(std::string_view file) {
        const std::string path = paths_join(this->root, file);
        std::string error;
        REQUIRE(paths_make_dirs(path.substr(0, path.rfind('/')), &error));
        test_write_file(path, "not a video");
    }
};

std::vector<std::string> keys_of(const test_recorder &rec) {
    std::vector<std::string> out;
    for (const result_item &item : rec.items) {
        out.push_back(item.key);
    }
    return out;
}

// the keys one query yields from a fresh instance
std::vector<std::string> keys_for(mpv_fixture *f, std::string_view query) {
    f->rec.items.clear();
    f->rec.diagnostics.clear();
    test_run_plugin_query(&f->rec, query);
    CHECK(f->rec.diagnostics.empty());
    return keys_of(f->rec);
}

const result_action &action_labeled(const result_item &item, std::string_view label) {
    for (const result_action &action : item.actions) {
        if (action.label == label) {
            return action;
        }
    }
    FAIL("no action " << label);
    return item.actions.front();
}

u32 invoke(test_plugin_session *session, const result_item &item, std::string_view label) {
    const result_action &action = action_labeled(item, label);
    REQUIRE(action.kind == action_kind::invoke);
    return session->plugin->invoke(session->state, str_from(action.args.at(0)), str_from(item.key));
}

bool create_fails(std::vector<std::pair<std::string, std::string>> settings) {
    test_recorder rec;
    rec.plugin = "mpv";
    rec.settings = std::move(settings);
    return test_plugin_create_fails(&rec);
}

// answers like mpv on a socket. after a quit it keeps accepting connections for QUIT_DELAY,
// then removes the socket file
struct fake_mpv final {
    static constexpr std::chrono::milliseconds QUIT_DELAY{150};

    std::string path;
    std::string title_json = "\"Big Buck Bunny\""; // media-title data, empty for unavailable
    bool paused = false;
    std::string playlist_json = "[]";
    std::string command_error = "success";

    int listen_fd = -1;
    std::atomic<bool> stopping = false;
    std::mutex mutex;
    std::vector<std::string> received; // request lines in arrival order
    std::thread thread;

    explicit fake_mpv(std::string socket) : path(std::move(socket)) {}

    ~fake_mpv() {
        this->stopping = true;
        if (this->thread.joinable()) {
            this->thread.join();
        }
        if (this->listen_fd >= 0) {
            ::close(this->listen_fd);
            ::unlink(this->path.c_str());
        }
    }

    fake_mpv(const fake_mpv &) = delete;
    fake_mpv &operator=(const fake_mpv &) = delete;
};

void fake_send(int fd, const std::string &line) {
    std::string_view data = line;
    while (!data.empty()) {
        const ssize_t n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n <= 0) {
            return;
        }
        data.remove_prefix(static_cast<std::size_t>(n));
    }
}

std::string request_id_of(std::string_view line) {
    constexpr std::string_view FIELD = "\"request_id\":";
    const std::size_t at = line.find(FIELD);
    if (at == std::string_view::npos) {
        return "0";
    }
    std::size_t end = at + FIELD.size();
    while (end < line.size() && str_ascii_digit(line[end])) {
        ++end;
    }
    return std::string{line.substr(at + FIELD.size(), end - at - FIELD.size())};
}

// answers one connection until the peer closes it. true after a quit
bool fake_serve(fake_mpv *f, int fd) {
    std::string pending;
    for (;;) {
        pollfd entry{fd, POLLIN, 0};
        if (::poll(&entry, 1, 5000) <= 0) {
            return false;
        }
        char buffer[4096];
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n <= 0) {
            return false;
        }
        pending.append(buffer, static_cast<std::size_t>(n));
        std::size_t newline = 0;
        while ((newline = pending.find('\n')) != std::string::npos) {
            const std::string line = pending.substr(0, newline);
            pending.erase(0, newline + 1);
            {
                const std::lock_guard<std::mutex> lock{f->mutex};
                f->received.push_back(line);
            }
            const std::string id = request_id_of(line);
            if (line.find("[\"quit\"]") != std::string::npos) {
                return true;
            }
            if (line.find("\"media-title\"") != std::string::npos) {
                // events arrive between replies
                fake_send(fd, "{\"event\":\"idle\"}\n");
                fake_send(
                    fd, f->title_json.empty()
                            ? "{\"request_id\":" + id + ",\"error\":\"property unavailable\"}\n"
                            : "{\"data\":" + f->title_json + ",\"request_id\":" + id + ",\"error\":\"success\"}\n");
            } else if (line.find("[\"get_property\",\"pause\"]") != std::string::npos) {
                fake_send(
                    fd, std::string{"{\"data\":"} +
                            (f->paused ? "true" : "false") +
                            ",\"request_id\":" +
                            id +
                            ",\"error\":\"success\"}\n");
            } else if (line.find("[\"get_property\",\"playlist\"]") != std::string::npos) {
                fake_send(fd, "{\"data\":" + f->playlist_json + ",\"request_id\":" + id + ",\"error\":\"success\"}\n");
            } else {
                fake_send(fd, "{\"request_id\":" + id + ",\"error\":\"" + f->command_error + "\"}\n");
            }
        }
    }
}

void fake_run(fake_mpv *f) {
    std::optional<steady_clock::time_point> remove_at;
    while (!f->stopping) {
        if (remove_at.has_value() && steady_clock::now() >= *remove_at) {
            // unlinking first: a connection attempt in between finds no file instead of a refusal
            ::unlink(f->path.c_str());
            ::close(f->listen_fd);
            f->listen_fd = -1;
            return;
        }
        pollfd entry{f->listen_fd, POLLIN, 0};
        if (::poll(&entry, 1, 5) <= 0) {
            continue;
        }
        const int fd = ::accept(f->listen_fd, nullptr, nullptr);
        if (fd < 0) {
            continue;
        }
        if (fake_serve(f, fd) && !remove_at.has_value()) {
            remove_at = steady_clock::now() + fake_mpv::QUIT_DELAY;
        }
        ::close(fd);
    }
}

void fake_start(fake_mpv *f) {
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    REQUIRE(f->path.size() < sizeof(address.sun_path));
    std::memcpy(address.sun_path, f->path.c_str(), f->path.size() + 1);
    f->listen_fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    REQUIRE(f->listen_fd >= 0);

    // the socket calls take the generic address type that every concrete one starts with
    REQUIRE(::bind(f->listen_fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0);
    REQUIRE(::listen(f->listen_fd, 16) == 0);
    f->thread = std::thread{fake_run, f};
}

std::vector<std::string> received_by(fake_mpv *f) {
    const std::lock_guard<std::mutex> lock{f->mutex};
    return f->received;
}

bool socket_exists(const std::string &path) {
    struct stat info{};
    return ::lstat(path.c_str(), &info) == 0;
}

} // namespace

TEST_CASE("mpv: search matches words anywhere in the relative path without extension", "[plugins][mpv]") {
    mpv_fixture f{
        "Concerts/[Live 2019]-Encore (Remastered) part 2.mkv",
        "Filme/Café – Noir.MP4",
        "a.webm",
        "Z.mkv",
        "notes.txt",
        ".mkv",
    };
    const std::string concert = "Concerts/[Live 2019]-Encore (Remastered) part 2.mkv";

    SECTION("listed extensions only, ordered bytewise by relative path") {
        CHECK(keys_for(&f, " ") == std::vector<std::string>{concert, "Filme/Café – Noir.MP4", "Z.mkv", "a.webm"});
    }
    SECTION("words match across punctuation, case and path separators") {
        CHECK(keys_for(&f, "encore") == std::vector<std::string>{concert});
        CHECK(keys_for(&f, "remaster live") == std::vector<std::string>{concert});
        CHECK(keys_for(&f, "2019 par") == std::vector<std::string>{concert});
        CHECK(keys_for(&f, "filme/CAFÉ") == std::vector<std::string>{"Filme/Café – Noir.MP4"});
    }
    SECTION("the extension is not searched") {
        CHECK(keys_for(&f, "remastered3").empty());
        CHECK(keys_for(&f, "mkv").empty());
    }
    SECTION("items stop at the cap") {
        f.rec.item_cap = 2;
        CHECK(keys_for(&f, " ").size() == 2);
    }
}

TEST_CASE("mpv: the filesystem order walks each directory's files before its subdirectories", "[plugins][mpv]") {
    mpv_fixture f{"z.mkv", "a/y.mkv", "a/s/x.mkv", "b/w.mkv"};
    f.rec.settings.emplace_back("order", "filesystem");
    test_plugin_session session{&f.rec};
    test_session_query(&session, " ");

    // the listing order of a and b is the filesystem's
    const std::vector<std::string> keys = keys_of(f.rec);
    CHECK(
        (keys == std::vector<std::string>{"z.mkv", "a/y.mkv", "a/s/x.mkv", "b/w.mkv"} ||
            keys == std::vector<std::string>{"z.mkv", "b/w.mkv", "a/y.mkv", "a/s/x.mkv"}));

    for (const result_item &item : f.rec.items) {
        f.rec.follow_ups.clear();
        invoke(&session, item, "Play");
        REQUIRE(f.rec.follow_ups.size() == 1);
        CHECK(f.rec.follow_ups[0].args.back() == paths_join(f.root, item.key));
    }
}

TEST_CASE("mpv: the collate order", "[plugins][mpv]") {
    SECTION("compares numbers by value and keeps each directory's subtree together") {
        mpv_fixture f{
            "ep 10.mkv",
            "ep 2.mkv",
            "apple.mkv",
            "Zebra.mkv",
            "Show/x.mkv",
            "Show - Extras/y.mkv",
            "あえ.mkv",
            "アう.mkv",
            "あい.mkv",
        };
        f.rec.settings.emplace_back("order", "collate");
        CHECK(
            keys_for(&f, " ") == std::vector<std::string>{
                                     "apple.mkv",
                                     "ep 2.mkv",
                                     "ep 10.mkv",
                                     "Show/x.mkv",
                                     "Show - Extras/y.mkv",
                                     "Zebra.mkv",
                                     "あい.mkv",
                                     "アう.mkv",
                                     "あえ.mkv",
                                 });
    }
    SECTION("follows the preferred language unless collation names one") {
        mpv_fixture f{"安.mkv", "愛.mkv", "亜.mkv"};
        f.rec.settings.emplace_back("order", "collate");
        f.rec.languages = {"ja"};
        CHECK(keys_for(&f, " ") == std::vector<std::string>{"亜.mkv", "愛.mkv", "安.mkv"});
        f.rec.settings.emplace_back("collation", "en");
        CHECK(keys_for(&f, " ") == std::vector<std::string>{"亜.mkv", "安.mkv", "愛.mkv"});
    }
}

TEST_CASE("mpv: the library follows file symlinks but not directory symlinks", "[plugins][mpv]") {
    mpv_fixture f{"real/clip.mkv"};
    REQUIRE(::symlink(paths_join(f.root, "real/clip.mkv").c_str(), paths_join(f.root, "linked.mkv").c_str()) == 0);
    REQUIRE(::symlink(paths_join(f.root, "real").c_str(), paths_join(f.root, "dir-link").c_str()) == 0);
    CHECK(keys_for(&f, " ") == std::vector<std::string>{"linked.mkv", "real/clip.mkv"});
}

TEST_CASE("mpv: directories below the root whose name starts with a dot", "[plugins][mpv]") {
    mpv_fixture f{".hidden/a.mkv", "shown/.trash/b.mkv", "shown/.c.mkv", "d.mkv"};
    const std::string dot_root = paths_join(f.scratch.path, ".videos");
    REQUIRE(::rename(f.root.c_str(), dot_root.c_str()) == 0);
    f.rec.settings[0].second = dot_root;

    SECTION("are hidden by default, unlike files and a dot root") {
        CHECK(keys_for(&f, " ") == std::vector<std::string>{"d.mkv", "shown/.c.mkv"});
    }
    SECTION("are listed when the setting is false") {
        f.rec.settings.emplace_back("hide_dot_directories", "false");
        CHECK(
            keys_for(&f, " ") ==
            std::vector<std::string>{".hidden/a.mkv", "d.mkv", "shown/.c.mkv", "shown/.trash/b.mkv"});
    }
}

TEST_CASE("mpv: a video item", "[plugins][mpv]") {
    mpv_fixture f{"Concerts/Live/Encore.mkv"};
    test_run_plugin_query(&f.rec, "encore");
    CHECK(f.rec.layout == section_layout::grid);
    REQUIRE(f.rec.items.size() == 1);
    const result_item &item = f.rec.items[0];
    CHECK(item.key == "Concerts/Live/Encore.mkv");
    CHECK(item.title == "Encore");
    CHECK(item.subtitle == "Concerts/Live/Encore.mkv");
    CHECK(item.image == item_image{image_kind::icon, "video-x-generic"});
    CHECK(item.completion.empty());

    std::vector<std::string> labels;
    for (const result_action &action : item.actions) {
        labels.push_back(action.label);
    }
    CHECK(labels == std::vector<std::string>{"Play", "Add to playlist", "Play in a loop", "Open directory"});
    const result_action &open = action_labeled(item, "Open directory");
    CHECK(open.kind == action_kind::open);
    CHECK(open.args == std::vector<std::string>{paths_join(f.root, "Concerts/Live")});
}

TEST_CASE("mpv: random mode", "[plugins][mpv]") {
    mpv_fixture f{"a1.mkv", "a2.mkv", "b1.mkv", "b2.mkv", "b3.mkv", "c1.mkv"};
    f.rec.settings.emplace_back("random_count", "3");

    SECTION("draws distinct items up to the count") {
        test_run_plugin_query(&f.rec, "mpv random");
        const std::vector<std::string> keys = keys_of(f.rec);
        CHECK(keys.size() == 3);
        CHECK(std::set<std::string>(keys.begin(), keys.end()).size() == 3);
    }
    SECTION("the remaining words filter, and fewer matches yield all of them") {
        test_run_plugin_query(&f.rec, "mpv random a");
        const std::vector<std::string> keys = keys_of(f.rec);
        CHECK(std::set<std::string>(keys.begin(), keys.end()) == std::set<std::string>{"a1.mkv", "a2.mkv"});
    }
    SECTION("files with the same filename appear once and don't reduce the item count") {
        for (const std::string_view file : {"x/clip.mkv", "y/clip.mkv", "z/clip.mkv", "clip.mp4", "clip 2.mkv"}) {
            f.add(file);
        }
        test_plugin_session session{&f.rec};
        for (u32 i = 0; i < 20; ++i) {
            f.rec.items.clear();
            test_session_query(&session, "mpv random clip");
            std::set<std::string> filenames;
            for (const std::string &key : keys_of(f.rec)) {
                filenames.insert(key.substr(key.rfind('/') + 1));
            }
            CHECK(f.rec.items.size() == 3);
            CHECK(filenames == std::set<std::string>{"clip.mkv", "clip.mp4", "clip 2.mkv"});
        }
    }
    SECTION("the prefix compares whole words case-insensitively") {
        test_run_plugin_query(&f.rec, "MPV  Random b");
        CHECK(keys_of(f.rec).size() == 3);
        f.rec.items.clear();
        test_run_plugin_query(&f.rec, "mpv randomb");
        CHECK(f.rec.items.empty());
    }
    SECTION("the completion is the unchanged query") {
        test_run_plugin_query(&f.rec, "mpv random c ");
        REQUIRE(f.rec.items.size() == 1);
        CHECK(f.rec.items[0].completion == "mpv random c ");
    }
    SECTION("a configured prefix") {
        f.rec.settings.emplace_back("random_prefix", "shuffle");
        test_run_plugin_query(&f.rec, "shuffle c");
        REQUIRE(f.rec.items.size() == 1);
        CHECK(f.rec.items[0].completion == "shuffle c");
    }
}

TEST_CASE("mpv: random repeat delay", "[plugins][mpv]") {
    mpv_fixture f{"a1.mkv", "a2.mkv", "b1.mkv", "b2.mkv", "b3.mkv", "c1.mkv"};
    f.rec.settings.emplace_back("random_repeat_delay", "1");
    const auto query_keys = [&f](test_plugin_session *session, std::string_view query) {
        f.rec.items.clear();
        test_session_query(session, query);
        const std::vector<std::string> keys = keys_of(f.rec);
        return std::set<std::string>(keys.begin(), keys.end());
    };

    SECTION("excludes a shown video for the configured number of generations") {
        f.rec.settings.emplace_back("random_count", "3");
        test_plugin_session session{&f.rec};
        const std::set<std::string> first = query_keys(&session, "mpv random");
        const std::set<std::string> second = query_keys(&session, "mpv random");
        const std::set<std::string> third = query_keys(&session, "mpv random");
        CHECK(first.size() == 3);
        CHECK(second.size() == 3);
        for (const std::string &key : second) {
            CHECK_FALSE(first.contains(key));
        }
        CHECK(third == first);
    }
    SECTION("excluded videos fill the selection after all other videos") {
        f.rec.settings.emplace_back("random_count", "4");
        test_plugin_session session{&f.rec};
        std::set<std::string> shown = query_keys(&session, "mpv random");
        const std::set<std::string> second = query_keys(&session, "mpv random");
        CHECK(second.size() == 4);
        shown.insert(second.begin(), second.end());
        CHECK(shown.size() == 6);
    }
    SECTION("applies to all files with the same filename") {
        for (const std::string_view file : {"x/clip.mkv", "y/clip.mkv", "clip 2.mkv"}) {
            f.add(file);
        }
        f.rec.settings.emplace_back("random_count", "1");
        test_plugin_session session{&f.rec};
        std::string previous;
        for (u32 i = 0; i < 20; ++i) {
            const std::set<std::string> keys = query_keys(&session, "mpv random clip");
            REQUIRE(keys.size() == 1);
            const std::string &key = *keys.begin();
            const std::string filename = key.substr(key.rfind('/') + 1);
            CHECK(filename != previous);
            previous = filename;
        }
    }
}

TEST_CASE("mpv: library diagnostics", "[plugins][mpv]") {
    SECTION("no extensions") {
        mpv_fixture f{"a.mkv"};
        std::erase_if(f.rec.settings, [](const auto &setting) {
            return setting.first == "extensions";
        });
        test_run_plugin_query(&f.rec, "a");
        CHECK(f.rec.items.empty());
        CHECK(f.rec.diagnostics == std::vector<std::string>{"No extensions are set, which leaves the library empty"});
    }
    SECTION("a missing root is scanned again on the next query") {
        mpv_fixture f{};
        const std::string root = paths_join(f.scratch.path, "later");
        f.rec.settings[0].second = root;
        test_plugin_session session{&f.rec};
        test_session_query(&session, "clip");
        CHECK(f.rec.items.empty());
        CHECK(f.rec.diagnostics == std::vector<std::string>{"Cannot read the library at " + root});

        std::string error;
        REQUIRE(paths_make_dirs(root, &error));
        test_write_file(paths_join(root, "clip.mkv"), "");
        f.rec.diagnostics.clear();
        test_session_query(&session, "clip");
        CHECK(f.rec.diagnostics.empty());
        CHECK(keys_of(f.rec) == std::vector<std::string>{"clip.mkv"});
    }
}

TEST_CASE("mpv: settings that fail create", "[plugins][mpv]") {
    const auto with = [](std::string key, std::string value) {
        std::vector<std::pair<std::string, std::string>> settings{{"root", "/videos"}, {"socket", "/tmp/mpv.sock"}};
        settings.emplace_back(std::move(key), std::move(value));
        return settings;
    };
    CHECK_FALSE(create_fails(with("random_count", "2147483647")));
    CHECK(create_fails(with("random_count", "0")));
    CHECK(create_fails(with("random_count", "12x")));
    CHECK_FALSE(create_fails(with("random_repeat_delay", "0")));
    CHECK(create_fails(with("timeout_ms", "2147483648")));
    CHECK(create_fails(with("timeout_ms", "")));
    CHECK_FALSE(create_fails(with("hide_dot_directories", "true")));
    CHECK(create_fails(with("hide_dot_directories", "yes")));
    CHECK(create_fails(with("append_keeps_shown", "1")));
    CHECK_FALSE(create_fails(with("order", "filesystem")));
    CHECK(create_fails(with("order", "natural")));
    CHECK_FALSE(create_fails(with("order", "collate")));
    CHECK(
        create_fails({{"root", "/videos"}, {"socket", "/tmp/mpv.sock"}, {"order", "collate"}, {"collation", "ja_JP"}}));
    CHECK(create_fails({{"socket", "/tmp/mpv.sock"}}));
    CHECK(create_fails({{"root", "/videos"}}));
}

TEST_CASE("mpv: paths expand a leading tilde and resolve against the config directory", "[plugins][mpv]") {
    mpv_fixture f{"clip.mkv"};
    f.rec.home = f.scratch.path;
    f.rec.config_dir = f.scratch.path;
    f.rec.settings[0].second = "~/videos/";
    f.rec.settings[1].second = "mpv.sock";
    test_run_plugin_query(&f.rec, "clip");
    REQUIRE(f.rec.items.size() == 1);
    CHECK(action_labeled(f.rec.items[0], "Open directory").args == std::vector<std::string>{f.root});

    fake_mpv mpv{f.socket};
    fake_start(&mpv);
    f.rec.items.clear();
    test_run_plugin_query(&f.rec, "mpv");
    CHECK(f.rec.diagnostics.empty());
    REQUIRE_FALSE(f.rec.items.empty());
    CHECK(f.rec.items[0].title == "Big Buck Bunny");
}

TEST_CASE("mpv: status mode", "[plugins][mpv]") {
    mpv_fixture f{"mpv intro.mkv", "other.mkv"};

    SECTION("an unreachable mpv becomes a diagnostic without search results") {
        test_run_plugin_query(&f.rec, "MPV");
        CHECK(f.rec.diagnostics == std::vector<std::string>{"mpv is not reachable at " + f.socket});
        CHECK(f.rec.items.empty());
    }
    SECTION("a list of only the status item without a playlist") {
        fake_mpv mpv{f.socket};
        mpv.title_json = "\"Caf\\u00e9 \\ud83c\\udfac\"";
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        CHECK(f.rec.diagnostics.empty());
        CHECK(f.rec.layout == section_layout::list);
        REQUIRE(f.rec.items.size() == 1);
        const result_item &status = f.rec.items[0];
        CHECK(status.title == "Café \xF0\x9F\x8E\xAC");
        CHECK(status.subtitle == "Playing");
        CHECK(status.image == item_image{image_kind::icon, "media-playback-pause"});
        CHECK(status.completion == "mpv");
    }
    SECTION("a single playlist entry adds no items") {
        fake_mpv mpv{f.socket};
        mpv.playlist_json = R"([{"filename":"/v/a.mkv","current":true,"playing":true,"id":1}])";
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        CHECK(keys_of(f.rec) == std::vector<std::string>{"/status"});
        REQUIRE(f.rec.items.size() == 1);
        REQUIRE(f.rec.items[0].actions.size() == 1);
        CHECK(f.rec.items[0].actions[0].label == "Toggle pause");
    }
    SECTION("Next and Previous appear only where the current entry has that neighbor") {
        const auto keys_with = [&f](std::string_view playlist) {
            fake_mpv mpv{f.socket};
            mpv.playlist_json = playlist;
            fake_start(&mpv);
            f.rec.items.clear();
            test_run_plugin_query(&f.rec, "mpv");
            return keys_of(f.rec);
        };

        CHECK(
            keys_with(R"([{"filename":"/v/a.mkv","current":true,"playing":true},{"filename":"/v/b.mkv"}])") ==
            std::vector<std::string>{"/status", "/next", "/playlist/0//v/a.mkv", "/playlist/1//v/b.mkv"});
        CHECK(
            keys_with(R"([{"filename":"/v/a.mkv"},{"filename":"/v/b.mkv","current":true,"playing":true}])") ==
            std::vector<std::string>{"/status", "/previous", "/playlist/0//v/a.mkv", "/playlist/1//v/b.mkv"});
        CHECK(
            keys_with(R"([{"filename":"/v/a.mkv"},{"filename":"/v/b.mkv"}])") ==
            std::vector<std::string>{"/status", "/playlist/0//v/a.mkv", "/playlist/1//v/b.mkv"});
    }
    SECTION("between two entries, Next, Previous and one item per entry") {
        fake_mpv mpv{f.socket};
        mpv.paused = true;
        mpv.playlist_json = R"([{"filename":")" +
                            f.root +
                            R"(/dir/a.mkv","id":1},)" +
                            R"({"filename":")" +
                            f.root +
                            R"(-old/b.mkv","current":true,"playing":true,)" +
                            R"("title":"Bee","id":2},)" +
                            R"({"filename":"https://example.org/c.webm","id":3,"playlist-path":"/v/list.m3u"}])";
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        CHECK(f.rec.diagnostics.empty());
        CHECK(
            keys_of(f.rec) == std::vector<std::string>{"/status", "/next", "/previous",
                                  "/playlist/0/" + f.root + "/dir/a.mkv", "/playlist/1/" + f.root + "-old/b.mkv",
                                  "/playlist/2/https://example.org/c.webm"});
        REQUIRE(f.rec.items.size() == 6);

        const result_item &next = f.rec.items[1];
        CHECK(next.title == "Next");
        CHECK(next.subtitle == "c");
        const result_item &previous = f.rec.items[2];
        CHECK(previous.title == "Previous");
        CHECK(previous.subtitle == "a");

        CHECK(f.rec.items[3].title == "a");
        CHECK(f.rec.items[3].subtitle == "dir/a.mkv");
        CHECK(f.rec.items[3].image == item_image{image_kind::icon, "video-x-generic"});
        CHECK(f.rec.items[4].title == "Bee");
        CHECK(f.rec.items[4].subtitle == f.root + "-old/b.mkv");
        CHECK(f.rec.items[4].image == item_image{image_kind::icon, "media-playback-start"});
        CHECK(f.rec.items[5].subtitle == "https://example.org/c.webm");
        for (const result_item &item : f.rec.items) {
            CHECK(item.completion == "mpv");
        }

        std::vector<bool> highlights;
        for (const result_item &item : f.rec.items) {
            highlights.push_back(item.highlight);
        }
        CHECK(highlights == std::vector<bool>{false, false, false, false, true, false});
    }
    SECTION("while switching entries, the title shows the entry switched to") {
        fake_mpv mpv{f.socket};
        mpv.playlist_json = R"([{"filename":"/v/a.mkv","playing":true,"id":1},)"
                            R"({"filename":"/v/b.mkv","current":true,"id":2}])";
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        REQUIRE_FALSE(f.rec.items.empty());
        CHECK(f.rec.items[0].title == "b");
    }
    SECTION("titles leave out a listed extension, ASCII case-insensitively") {
        fake_mpv mpv{f.socket};
        mpv.title_json = "\"Clip.MKV\"";
        mpv.playlist_json = R"([{"filename":"/v/Clip.MKV","current":true,"playing":true},)"
                            R"({"filename":"/v/other.avi"}])";
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        REQUIRE(f.rec.items.size() == 4);
        CHECK(f.rec.items[0].title == "Clip");
        CHECK(f.rec.items[1].subtitle == "other.avi");
        CHECK(f.rec.items[2].title == "Clip");
        CHECK(f.rec.items[3].title == "other.avi");
    }
    SECTION("paused and without media") {
        fake_mpv mpv{f.socket};
        mpv.title_json.clear();
        mpv.paused = true;
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv");
        REQUIRE_FALSE(f.rec.items.empty());
        CHECK(f.rec.items[0].title == "Nothing is playing");
        CHECK(f.rec.items[0].subtitle == "Paused");
        CHECK(f.rec.items[0].image == item_image{image_kind::icon, "media-playback-start"});
    }
    SECTION("only the exact words select it") {
        fake_mpv mpv{f.socket};
        fake_start(&mpv);
        test_run_plugin_query(&f.rec, "mpv intro");
        CHECK(keys_of(f.rec) == std::vector<std::string>{"mpv intro.mkv"});
        CHECK(received_by(&mpv).empty());
    }
}

TEST_CASE("mpv: status mode actions send their command and keep the window shown", "[plugins][mpv]") {
    mpv_fixture f{};
    fake_mpv mpv{f.socket};
    mpv.playlist_json = R"([{"filename":"/v/a.mkv"},{"filename":"/v/b.mkv","current":true,"playing":true},)"
                        R"({"filename":"/v/c.mkv"}])";
    fake_start(&mpv);
    test_plugin_session session{&f.rec};
    test_session_query(&session, "mpv");
    REQUIRE(f.rec.items.size() == 6);

    const auto sends = [&mpv](u32 disposition, std::string_view command) {
        CHECK(disposition == KBL_INVOKE_KEEP_SHOWN);
        const std::vector<std::string> received = received_by(&mpv);
        REQUIRE_FALSE(received.empty());
        CHECK(received.back().find("\"command\":" + std::string{command}) != std::string::npos);
    };
    sends(invoke(&session, f.rec.items[0], "Toggle pause"), R"(["cycle","pause"])");
    sends(invoke(&session, f.rec.items[1], "Next"), R"(["playlist-next"])");
    sends(invoke(&session, f.rec.items[2], "Previous"), R"(["playlist-prev"])");
    sends(invoke(&session, f.rec.items[5], "Jump to"), R"(["playlist-play-index","2"])");
    sends(invoke(&session, f.rec.items[0], "Remove from playlist"), R"(["playlist-remove","current"])");
    sends(invoke(&session, f.rec.items[4], "Remove from playlist"), R"(["playlist-remove","1"])");
    CHECK(f.rec.follow_ups.empty());
}

TEST_CASE("mpv: play", "[plugins][mpv]") {
    mpv_fixture f{"dir/clip.mkv"};
    const std::string source = paths_join(f.root, "dir/clip.mkv");
    const std::string ipc_server = "--input-ipc-server=" + f.socket;
    f.rec.settings.emplace_back("player", "mpv");
    f.rec.settings.emplace_back("player", "--fs");
    f.rec.settings.emplace_back("timeout_ms", "5000");

    const auto spawned = [&f](std::string_view label) {
        test_plugin_session session{&f.rec};
        test_session_query(&session, "clip");
        REQUIRE(f.rec.items.size() == 1);
        CHECK(invoke(&session, f.rec.items[0], label) == KBL_INVOKE_HIDE);
        REQUIRE(f.rec.follow_ups.size() == 1);
        CHECK(f.rec.follow_ups[0].kind == action_kind::spawn);
        return f.rec.follow_ups[0].args;
    };

    SECTION("without a running mpv") {
        CHECK(spawned("Play") == std::vector<std::string>{"mpv", "--fs", ipc_server, source});
    }
    SECTION("in a loop") {
        CHECK(
            spawned("Play in a loop") ==
            std::vector<std::string>{"mpv", "--fs", ipc_server, "--loop-file=inf", source});
    }
    SECTION("a running mpv quits, and its socket is gone before the spawn") {
        fake_mpv mpv{f.socket};
        fake_start(&mpv);
        CHECK(spawned("Play") == std::vector<std::string>{"mpv", "--fs", ipc_server, source});
        CHECK_FALSE(socket_exists(f.socket));
        const std::vector<std::string> received = received_by(&mpv);
        REQUIRE(received.size() == 1);
        CHECK(received[0].find("\"command\":[\"quit\"]") != std::string::npos);
    }
}

TEST_CASE("mpv: add to playlist", "[plugins][mpv]") {
    mpv_fixture f{"say \"hi\".mkv"};
    const std::string source = paths_join(f.root, "say \"hi\".mkv");

    const auto add = [&f]() {
        test_plugin_session session{&f.rec};
        test_session_query(&session, "say");
        REQUIRE(f.rec.items.size() == 1);
        return invoke(&session, f.rec.items[0], "Add to playlist");
    };

    SECTION("appends to a running mpv and keeps the window shown") {
        fake_mpv mpv{f.socket};
        fake_start(&mpv);
        CHECK(add() == KBL_INVOKE_KEEP_RESULTS);
        CHECK(f.rec.follow_ups.empty());
        const std::vector<std::string> received = received_by(&mpv);
        REQUIRE(received.size() == 1);
        const std::string escaped = paths_join(f.root, "say \\\"hi\\\".mkv");
        CHECK(received[0].find("\"command\":[\"loadfile\",\"" + escaped + "\",\"append-play\"]") != std::string::npos);
        CHECK(socket_exists(f.socket));
    }
    SECTION("hides the window without append_keeps_shown") {
        f.rec.settings.emplace_back("append_keeps_shown", "false");
        fake_mpv mpv{f.socket};
        fake_start(&mpv);
        CHECK(add() == KBL_INVOKE_HIDE);
    }
    SECTION("an error reply starts nothing") {
        fake_mpv mpv{f.socket};
        mpv.command_error = "error running command";
        fake_start(&mpv);
        add();
        CHECK(f.rec.follow_ups.empty());
    }
    SECTION("without a running mpv it plays and keeps the results") {
        CHECK(add() == KBL_INVOKE_KEEP_RESULTS);
        REQUIRE(f.rec.follow_ups.size() == 1);
        CHECK(f.rec.follow_ups[0].args == std::vector<std::string>{"mpv", "--input-ipc-server=" + f.socket, source});
    }
}

#ifdef KBD_LAUNCHER_MPV_THUMBNAILS

namespace {

// 64-bit FNV-1a of the absolute path in 16 lowercase hex digits, plus ".jpg"
std::string expected_thumbnail_name(std::string_view source) {
    u64 hash = 0xcbf29ce484222325ull;
    for (const char c : source) {
        hash ^= static_cast<u8>(c);
        hash *= 0x100000001b3ull;
    }
    char name[17];
    std::snprintf(name, sizeof(name), "%016llx", static_cast<unsigned long long>(hash));
    return std::string{name} + ".jpg";
}

timespec mtime_of(const std::string &path) {
    struct stat info{};
    REQUIRE(::stat(path.c_str(), &info) == 0);
    return info.st_mtim;
}

void set_mtime(const std::string &path, timespec mtime) {
    const timespec times[2] = {{0, UTIME_OMIT}, mtime};
    REQUIRE(::utimensat(AT_FDCWD, path.c_str(), times, 0) == 0);
}

void make_visible(test_plugin_session *session, std::initializer_list<std::string_view> keys) {
    std::vector<kbl_str> strs;
    for (const std::string_view key : keys) {
        strs.push_back(str_from(key));
    }
    session->plugin->visible(session->state, 1, strs.data(), static_cast<u32>(strs.size()));
}

// a YUV4MPEG2 stream of gray frames, which FFmpeg reads without any codec library
std::string gray_y4m(u32 frames) {
    constexpr u32 WIDTH = 64;
    constexpr u32 HEIGHT = 48;
    std::string out = "YUV4MPEG2 W64 H48 F25:1 Ip A1:1 C420jpeg\n";
    for (u32 i = 0; i < frames; ++i) {
        out += "FRAME\n";
        out.append(WIDTH * HEIGHT + 2 * (WIDTH / 2) * (HEIGHT / 2), '\x80');
    }
    return out;
}

} // namespace

TEST_CASE("mpv: a thumbnail is reused while its modification time matches the video", "[plugins][mpv]") {
    mpv_fixture f{"clip.mkv"};
    const std::string source = paths_join(f.root, "clip.mkv");
    const std::string thumbnail = paths_join(f.private_dir, expected_thumbnail_name(source));
    test_write_file(thumbnail, "cached");

    SECTION("matching") {
        set_mtime(thumbnail, mtime_of(source));
        test_plugin_session session{&f.rec};
        test_session_query(&session, "clip");
        make_visible(&session, {"clip.mkv"});
        const std::vector<image_update> images = test_recorded_images(f.rec);
        REQUIRE(images.size() == 1);
        CHECK(images[0].key == "clip.mkv");
        CHECK(images[0].image == item_image{image_kind::file, thumbnail});
    }
    SECTION("differing, with a video that can't be decoded") {
        set_mtime(thumbnail, timespec{1000, 0});
        test_plugin_session session{&f.rec};
        test_session_query(&session, "clip");
        make_visible(&session, {"clip.mkv"});
        test_session_destroy(&session);
        CHECK(test_recorded_images(f.rec).empty());
        CHECK(test_read_file(thumbnail) == "cached");
    }
}

TEST_CASE("mpv: playlist entries get a thumbnail only below the root", "[plugins][mpv]") {
    mpv_fixture f{};
    const std::string outside_dir = paths_join(f.scratch.path, "outside");
    std::string error;
    REQUIRE(paths_make_dirs(outside_dir, &error));
    const std::string inside = paths_join(f.root, "in.mkv");
    const std::string outside = paths_join(outside_dir, "out.mkv");

    // valid cached thumbnails for both, so only the root decides
    for (const std::string &source : {inside, outside}) {
        test_write_file(source, "not a video");
        const std::string thumbnail = paths_join(f.private_dir, expected_thumbnail_name(source));
        test_write_file(thumbnail, "cached");
        set_mtime(thumbnail, mtime_of(source));
    }

    fake_mpv mpv{f.socket};
    mpv.playlist_json =
        R"([{"filename":")" + inside + R"(","current":true,"playing":true},)" + R"({"filename":")" + outside + R"("}])";
    fake_start(&mpv);
    test_plugin_session session{&f.rec};
    test_session_query(&session, "mpv");
    REQUIRE(f.rec.items.size() == 4);
    const std::string inside_key = f.rec.items[2].key;
    make_visible(&session, {inside_key, f.rec.items[3].key});

    const std::vector<image_update> images = test_recorded_images(f.rec);
    REQUIRE(images.size() == 1);
    CHECK(images[0].key == inside_key);
    CHECK(images[0].image == item_image{image_kind::file, paths_join(f.private_dir, expected_thumbnail_name(inside))});
}

TEST_CASE("mpv: a generated thumbnail carries the video's modification time", "[plugins][mpv]") {
    mpv_fixture f{};
    f.rec.settings.emplace_back("extensions", "y4m");
    const std::string source = paths_join(f.root, "gray.y4m");
    test_write_file(source, gray_y4m(50));
    set_mtime(source, timespec{1700000000, 123456789});
    const std::string thumbnail = paths_join(f.private_dir, expected_thumbnail_name(source));

    test_plugin_session session{&f.rec};
    test_session_query(&session, "gray");
    REQUIRE(f.rec.items.size() == 1);
    make_visible(&session, {"gray.y4m", "not-a-key.mkv"});
    const steady_clock::time_point deadline = steady_clock::now() + std::chrono::seconds{10};
    while (test_recorded_images(f.rec).empty() && steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds{10});
    }
    test_session_destroy(&session);

    const std::vector<image_update> images = test_recorded_images(f.rec);
    REQUIRE(images.size() == 1);
    CHECK(images[0].image == item_image{image_kind::file, thumbnail});
    const std::optional<std::string> jpeg = test_read_file(thumbnail);
    REQUIRE(jpeg.has_value());
    CHECK(jpeg->starts_with("\xff\xd8\xff"));
    const timespec mtime = mtime_of(thumbnail);
    CHECK(mtime.tv_sec == 1700000000);
    CHECK(mtime.tv_nsec == 123456789);
    std::vector<std::string> names;
    REQUIRE(test_list_dir(f.private_dir, &names));
    CHECK(names == std::vector<std::string>{expected_thumbnail_name(source)});
}

#endif
