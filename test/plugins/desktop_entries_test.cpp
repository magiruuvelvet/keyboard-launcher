#include "core/results.h"
#include "core/str.h"
#include "core/types.h"
#include "test_plugin.h"
#include "test_scratch.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <sys/stat.h>
#include <unistd.h>

namespace {

using argv = std::vector<std::string>;

// directories of entry files below a scratch directory, which is also the config directory
struct apps_fixture final {
    test_scratch_dir dir;
    test_recorder rec;

    explicit apps_fixture() {
        this->rec.plugin = "desktop-entries";
        this->rec.config_dir = this->dir.path;
    }

    // a new directory, listed in directories
    std::string add_dir(std::string_view name) {
        const std::string path = str_path_join(this->dir.path, name);
        REQUIRE(::mkdir(path.c_str(), 0700) == 0);
        this->rec.settings.emplace_back("directories", path);
        return path;
    }

    void set(std::string_view key, std::string_view value) {
        this->rec.settings.emplace_back(key, value);
    }

    std::vector<result_item> run(std::optional<std::string_view> filter = "") {
        this->rec.items.clear();
        this->rec.diagnostics.clear();
        test_run_plugin_query(&this->rec, filter);
        CHECK(this->rec.layout == section_layout::list);
        return std::move(this->rec.items);
    }
};

std::string app_entry(std::string_view name, std::string_view exec, std::string_view extra = {}) {
    return "[Desktop Entry]\nType=Application\nName=" +
           std::string{name} +
           "\nExec=" +
           std::string{exec} +
           "\n" +
           std::string{extra};
}

void write_entry(const std::string &dir, std::string_view file, std::string_view content) {
    test_write_file(str_path_join(dir, file), content);
}

std::vector<std::string> keys_of(const std::vector<result_item> &items) {
    std::vector<std::string> keys;
    for (const result_item &item : items) {
        keys.push_back(item.key);
    }
    return keys;
}

std::vector<std::string> labels_of(const result_item &item) {
    std::vector<std::string> labels;
    for (const result_action &action : item.actions) {
        labels.push_back(action.label);
    }
    return labels;
}

// the single item of one entry file under the given settings
result_item only_item(std::string_view content, std::vector<std::pair<std::string, std::string>> settings = {}) {
    apps_fixture f;
    write_entry(f.add_dir("apps"), "app.desktop", content);
    for (const auto &[key, value] : settings) {
        f.set(key, value);
    }
    std::vector<result_item> items = f.run();
    REQUIRE(items.size() == 1);
    return std::move(items[0]);
}

bool create_refused(std::vector<std::pair<std::string, std::string>> settings, std::vector<std::string> empty = {}) {
    test_recorder rec;
    rec.plugin = "desktop-entries";
    rec.settings = std::move(settings);
    rec.empty_lists = std::move(empty);
    return test_plugin_create_fails(&rec);
}

} // namespace

TEST_CASE(
    "desktop-entries: items are ordered by title and carry name, generic name and Launch",
    "[plugins][desktop-entries]") {
    apps_fixture f;
    const std::string apps = f.add_dir("apps");
    write_entry(apps, "zeta.desktop", app_entry("Alpha", "alpha", "GenericName=First\n"));
    write_entry(apps, "alpha.desktop", app_entry("Beta", "beta --x"));
    write_entry(apps, "readme.txt", app_entry("Text", "text"));

    const std::vector<result_item> items = f.run(std::nullopt);
    REQUIRE(items.size() == 2);
    CHECK(items[0].key == "zeta.desktop");
    CHECK(items[0].title == "Alpha");
    CHECK(items[0].subtitle == "First");
    CHECK(items[0].completion.empty());
    CHECK(items[1].key == "alpha.desktop");
    CHECK(items[1].subtitle.empty());
    REQUIRE(items[1].actions.size() == 2);
    CHECK(items[1].actions[0].label == "Launch");
    CHECK(items[1].actions[0].kind == action_kind::spawn);
    CHECK(items[1].actions[0].args == argv{"beta", "--x"});
    CHECK(items[1].actions[0].cwd.empty());
}

TEST_CASE(
    "desktop-entries: entries that are hidden, no application or malformed are skipped", "[plugins][desktop-entries]") {
    apps_fixture f;
    const std::string apps = f.add_dir("apps");
    write_entry(apps, "ok.desktop", app_entry("Ok", "ok", "NoDisplay=true\nOnlyShowIn=None;\n"));
    write_entry(apps, "hidden.desktop", app_entry("Hidden", "hidden", "Hidden=true\n"));
    write_entry(apps, "link.desktop", "[Desktop Entry]\nType=Link\nName=Link\nExec=x\nURL=https://example.org\n");
    write_entry(apps, "no-exec.desktop", "[Desktop Entry]\nType=Application\nName=No exec\n");
    write_entry(apps, "no-group.desktop", "[Other]\nType=Application\nName=Other\nExec=x\n");
    write_entry(apps, "utf8.desktop", app_entry("Bad \xFF", "x"));
    write_entry(apps, "line.desktop", app_entry("Line", "x", "just text\n"));
    write_entry(apps, "repeat.desktop", app_entry("Repeat", "x", "Name=Again\n"));
    write_entry(apps, "repeat-other.desktop", app_entry("Repeat", "x", "[X-Extra]\nKey=a\nKey=b\n"));
    write_entry(apps, "invalid-exec.desktop", app_entry("Invalid", "\"x"));
    CHECK(keys_of(f.run()) == std::vector<std::string>{"ok.desktop"});
}

TEST_CASE(
    "desktop-entries: the first directory wins per file name, symbolic links are followed",
    "[plugins][desktop-entries]") {
    apps_fixture f;
    const std::string first = f.add_dir("first");
    const std::string second = f.add_dir("second");
    write_entry(first, "a.desktop", app_entry("First A", "a1"));
    write_entry(second, "a.desktop", app_entry("Second A", "a2"));
    write_entry(second, "b.desktop", app_entry("Second B", "b"));
    write_entry(f.dir.path, "target", app_entry("Linked", "linked"));
    REQUIRE(::symlink(str_path_join(f.dir.path, "target").c_str(), str_path_join(second, "c.desktop").c_str()) == 0);
    REQUIRE(::mkdir(str_path_join(first, "b.desktop").c_str(), 0700) == 0);

    const std::vector<result_item> items = f.run();
    REQUIRE(items.size() == 3);
    CHECK(items[0].title == "First A");
    CHECK(items[1].title == "Linked");
    CHECK(items[2].title == "Second B");
}

TEST_CASE(
    "desktop-entries: directories resolve against the config directory and an unreadable one is reported",
    "[plugins][desktop-entries]") {
    apps_fixture f;
    REQUIRE(::mkdir(str_path_join(f.dir.path, "apps").c_str(), 0700) == 0);
    write_entry(str_path_join(f.dir.path, "apps"), "a.desktop", app_entry("A", "a"));
    f.set("directories", "missing");
    f.set("directories", "apps/");

    test_plugin_session session{&f.rec};
    test_session_query(&session, "");
    CHECK(keys_of(f.rec.items) == std::vector<std::string>{"a.desktop"});
    CHECK(f.rec.diagnostics == std::vector<std::string>{"Cannot read the directory " + f.dir.path + "/missing"});

    // read again on the next query, and kept once every directory was read
    const std::string missing = str_path_join(f.dir.path, "missing");
    REQUIRE(::mkdir(missing.c_str(), 0700) == 0);
    write_entry(missing, "b.desktop", app_entry("B", "b"));
    f.rec.items.clear();
    f.rec.diagnostics.clear();
    test_session_query(&session, "");
    CHECK(keys_of(f.rec.items) == std::vector<std::string>{"a.desktop", "b.desktop"});
    CHECK(f.rec.diagnostics.empty());

    write_entry(missing, "c.desktop", app_entry("C", "c"));
    f.rec.items.clear();
    test_session_query(&session, "");
    CHECK(keys_of(f.rec.items) == std::vector<std::string>{"a.desktop", "b.desktop"});
}

TEST_CASE("desktop-entries: create refuses invalid settings", "[plugins][desktop-entries]") {
    CHECK(create_refused({}));
    CHECK(create_refused({{"directories", ""}}));
    CHECK_FALSE(create_refused({{"directories", "/apps"}}));

    for (const std::string_view key : {"launcher", "terminal"}) {
        INFO(key);
        const std::string name{key};
        const std::string placeholder = key == "launcher" ? "{desktop}" : "{argv}";
        CHECK(create_refused({{"directories", "/apps"}}, {name}));
        CHECK(create_refused({{"directories", "/apps"}, {name, ""}, {name, "x"}}));
        CHECK(create_refused({{"directories", "/apps"}, {name, placeholder}}));
        CHECK(create_refused({{"directories", "/apps"}, {name, "run"}, {name, placeholder}, {name, placeholder}}));
        CHECK_FALSE(create_refused({{"directories", "/apps"}, {name, "run"}, {name, placeholder}, {name, "{x}"}}));
    }
    CHECK_FALSE(create_refused({{"directories", "/apps"}, {"launcher", "run"}, {"launcher", "--file={desktop}"}}));
    CHECK(create_refused({{"directories", "/apps"}, {"terminal", "run"}, {"terminal", "--cmd={argv}"}}));
}

TEST_CASE(
    "desktop-entries: localized Name and GenericName follow the preferred languages", "[plugins][desktop-entries]") {
    const std::string content = app_entry(
        "Plain", "x",
        "Name[de]=Deutsch\nName[de_AT]=Oesterreich\nName[pt]=Portugues\nName[pt_PT]=Portugal\n"
        "Name[sr@latin]=Latinica\nName[fr.UTF-8]=Encoded\n"
        "GenericName=Generic\nGenericName[de]=Allgemein\n");
    const auto title_for = [&content](std::vector<std::string> languages) {
        apps_fixture f;
        write_entry(f.add_dir("apps"), "app.desktop", content);
        f.rec.languages = std::move(languages);
        std::vector<result_item> items = f.run();
        REQUIRE(items.size() == 1);
        return items[0].title + "|" + items[0].subtitle;
    };
    CHECK(title_for({}) == "Plain|Generic");
    CHECK(title_for({"de-AT"}) == "Oesterreich|Allgemein");
    CHECK(title_for({"de-CH"}) == "Deutsch|Allgemein");
    CHECK(title_for({"de"}) == "Deutsch|Allgemein");
    CHECK(title_for({"en", "de-AT"}) == "Oesterreich|Allgemein");
    CHECK(title_for({"de-Latn-AT"}) == "Oesterreich|Allgemein");
    CHECK(title_for({"pt-BR", "pt-PT"}) == "Portugues|Generic");
    CHECK(title_for({"sr", "fr"}) == "Plain|Generic");
}

TEST_CASE(
    "desktop-entries: the filter reads the unlocalized and the selected Name only", "[plugins][desktop-entries]") {
    apps_fixture f;
    write_entry(
        f.add_dir("apps"), "files.desktop",
        app_entry("Files", "nautilus", "Name[de]=Dateien\nName[fr]=Fichiers\nGenericName=Browser\nComment=Manager\n"));
    f.rec.languages = {"de"};
    CHECK(f.run("FILES").size() == 1);
    CHECK(f.run("datei").size() == 1);
    CHECK(f.run("files dateien").size() == 1);
    CHECK(f.run("fichiers").empty());
    CHECK(f.run("browser").empty());
    CHECK(f.run("nautilus").empty());
    CHECK(f.run("files.desktop").empty());
}

TEST_CASE("desktop-entries: Icon becomes a file, a theme icon or the executable icon", "[plugins][desktop-entries]") {
    const auto image_for = [](std::string_view icon) {
        return only_item(app_entry("A", "a", "Icon=" + std::string{icon} + "\n")).image;
    };
    CHECK(image_for("firefox") == item_image{image_kind::icon, "firefox"});
    CHECK(image_for("/usr/share/icons/a.png") == item_image{image_kind::file, "/usr/share/icons/a.png"});
    CHECK(image_for("~/icons/a.svg") == item_image{image_kind::file, "/home/user/icons/a.svg"});
    CHECK(image_for("") == item_image{image_kind::icon, "application-x-executable"});
    CHECK(image_for("icons/a.png") == item_image{image_kind::icon, "application-x-executable"});
    CHECK(only_item(app_entry("A", "a")).image == item_image{image_kind::icon, "application-x-executable"});
}

TEST_CASE("desktop-entries: desktop actions follow Actions, leaving out invalid ones", "[plugins][desktop-entries]") {
    const result_item item = only_item(app_entry(
        "Browser", "browser %u",
        "Actions=private;missing;nameless;window;bad;\nPath=~/work\n"
        "[Desktop Action window]\nName=New window\nName[de]=Neues Fenster\nExec=browser --new-window\n"
        "[Desktop Action private]\nName=Private\nExec=browser --private %c\n"
        "[Desktop Action nameless]\nExec=browser\n"
        "[Desktop Action bad]\nName=Bad\nExec=browser %x\n"));
    CHECK(labels_of(item) == std::vector<std::string>{"Launch", "Private", "New window", "Copy command"});
    CHECK(item.actions[0].args == argv{"browser"});
    CHECK(item.actions[1].args == argv{"browser", "--private", "Browser"});
    CHECK(item.actions[2].args == argv{"browser", "--new-window"});
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK(item.actions[i].cwd == "/home/user/work");
    }
}

TEST_CASE(
    "desktop-entries: a relative Path skips the entry, or leaves only the launcher", "[plugins][desktop-entries]") {
    const std::string content = app_entry("A", "a", "Path=work\nActions=x;\n[Desktop Action x]\nName=X\nExec=a --x\n");
    apps_fixture f;
    write_entry(f.add_dir("apps"), "a.desktop", content);
    CHECK(f.run().empty());

    const result_item item = only_item(content, {{"launcher", "dex"}});
    CHECK(labels_of(item) == std::vector<std::string>{"Launch", "Copy command"});
    CHECK(item.actions[0].cwd.empty());
}

TEST_CASE("desktop-entries: the launcher starts Launch from the entry's path", "[plugins][desktop-entries]") {
    const std::string content = app_entry("A", "a", "Path=/work\nActions=x;\n[Desktop Action x]\nName=X\nExec=a --x\n");
    const auto launch_for = [&content](std::vector<std::pair<std::string, std::string>> launcher) {
        apps_fixture f;
        const std::string apps = f.add_dir("apps");
        write_entry(apps, "a.desktop", content);
        for (const auto &[key, value] : launcher) {
            f.set(key, value);
        }
        const std::vector<result_item> items = f.run();
        REQUIRE(items.size() == 1);
        REQUIRE(items[0].actions.size() == 3);
        CHECK(items[0].actions[0].cwd.empty());
        CHECK(items[0].actions[1].args == argv{"a", "--x"});
        CHECK(items[0].actions[1].cwd == "/work");
        argv args = items[0].actions[0].args;
        for (std::string &arg : args) {
            arg = arg == apps + "/a.desktop" ? "PATH" : arg;
        }
        return args;
    };
    CHECK(launch_for({{"launcher", "~/bin/dex"}}) == argv{"/home/user/bin/dex", "PATH"});
    CHECK(
        launch_for({{"launcher", "gio"}, {"launcher", "launch"}, {"launcher", "{desktop}"}}) ==
        argv{"gio", "launch", "PATH"});
    CHECK(launch_for({{"launcher", "run"}, {"launcher", "--file={desktop}"}, {"launcher", "-v"}})[1].ends_with(
        "/apps/a.desktop"));
    const argv twice = launch_for({{"launcher", "run"}, {"launcher", "{desktop}:{desktop}"}, {"launcher", "{x}"}});
    REQUIRE(twice.size() == 3);
    CHECK(twice[1].find("a.desktop:/") != std::string::npos);
    CHECK(twice[1].ends_with("/apps/a.desktop"));
    CHECK(twice[2] == "{x}");
}

TEST_CASE(
    "desktop-entries: Terminal entries are listed only with a terminal and run inside it",
    "[plugins][desktop-entries]") {
    const std::string content = app_entry(
        "Top", "top -d \"\" 'a b'",
        "Terminal=true\nPath=/tmp\nActions=tree;\n[Desktop Action tree]\nName=Tree\nExec=top -H\n");

    for (const bool launcher : {false, true}) {
        apps_fixture f;
        write_entry(f.add_dir("apps"), "top.desktop", content);
        if (launcher) {
            f.set("launcher", "dex");
        }
        CHECK(f.run().empty());
    }

    const auto actions_for = [&content](std::vector<std::pair<std::string, std::string>> settings) {
        return only_item(content, std::move(settings)).actions;
    };

    std::vector<result_action> actions = actions_for({{"terminal", "foot"}});
    REQUIRE(actions.size() == 3);
    CHECK(actions[0].args == argv{"foot", "top", "-d", "", "a b"});
    CHECK(actions[0].cwd == "/tmp");
    CHECK(actions[1].args == argv{"foot", "top", "-H"});
    CHECK(actions[1].cwd == "/tmp");

    actions = actions_for({{"terminal", "kitty"}, {"terminal", "--hold"}, {"terminal", "{argv}"}});
    CHECK(actions.at(0).args == argv{"kitty", "--hold", "top", "-d", "", "a b"});

    actions = actions_for({{"terminal", "~/term"}, {"terminal", "{argv}"}, {"terminal", "--end"}});
    CHECK(actions.at(0).args == argv{"/home/user/term", "top", "-d", "", "a b", "--end"});

    actions = actions_for({{"terminal", "foot"}, {"launcher", "dex"}});
    REQUIRE(actions.size() == 3);
    CHECK(actions[0].args.at(0) == "dex");
    CHECK(actions[0].cwd.empty());
    CHECK(actions[1].args == argv{"foot", "top", "-H"});
}

TEST_CASE("desktop-entries: Copy command copies Launch as a shell command, last", "[plugins][desktop-entries]") {
    const auto copied = [](std::string_view content, std::vector<std::pair<std::string, std::string>> settings = {}) {
        const result_item item = only_item(content, std::move(settings));
        const result_action &copy = item.actions.back();
        CHECK(copy.label == "Copy command");
        CHECK(copy.kind == action_kind::copy);
        CHECK_FALSE(copy.sensitive);
        REQUIRE(copy.args.size() == 1);
        return copy.args[0];
    };

    CHECK(copied(app_entry("A", "prog --flag=1 %c %U")) == "prog --flag=1 A");
    CHECK(copied(app_entry("A", R"(sh -c 'echo "it'\\''s"' "" a\\ b)")) == R"(sh -c 'echo "it'\''s"' '' 'a b')");
    CHECK(copied(app_entry("A", "prog", "Path=/my work\n")) == "cd -- '/my work' && prog");
    CHECK(
        copied(app_entry("A", "top -H", "Terminal=true\nPath=/tmp\n"), {{"terminal", "foot"}}) ==
        "cd -- /tmp && foot top -H");

    const std::string launched = copied(app_entry("A", "prog", "Path=/work\n"), {{"launcher", "dex"}});
    CHECK(launched.starts_with("dex /"));
    CHECK(launched.ends_with("/apps/app.desktop"));
}

TEST_CASE("desktop-entries: Copy command keeps its slot under the action limit", "[plugins][desktop-entries]") {
    std::string ids = "Actions=";
    std::string groups;
    for (u32 i = 0; i < KBL_MAX_ACTIONS; ++i) {
        const std::string id = "a" + std::to_string(i);
        ids.append(id).push_back(';');
        groups.append("[Desktop Action " + id + "]\nName=" + id + "\nExec=prog " + id + "\n");
    }
    const std::vector<std::string> labels = labels_of(only_item(app_entry("A", "prog", ids + "\n" + groups)));
    REQUIRE(labels.size() == KBL_MAX_ACTIONS);
    CHECK(labels[KBL_MAX_ACTIONS - 2] == "a" + std::to_string(KBL_MAX_ACTIONS - 3));
    CHECK(labels.back() == "Copy command");
}
